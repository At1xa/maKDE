/*
 * Disposable status-surface test: only this process's own status items are
 * rehosted.
 */
#define TEST_APPKIT
#define TEST_MACH
static void require(int ok, const char *msg);
#define REQUIRE(e, m) require(!!(e), (m))
#include "helpers.h"
#import <objc/message.h>
#import <objc/runtime.h>
#include <IOSurface/IOSurfaceRef.h>
#include <dlfcn.h>
#include <math.h>
#include <stdint.h>

#include "../src/objc.h"
#include "../src/menubar/remote.h"
#include "../src/menubar/popup-place.h"
#include "../src/menubar/status-pixels.h"
#include "../src/menubar/status-render.h"

typedef const char *(*Call)(const char *, const char *);
static const char *runtimePath;
static unsigned actions;

static void require(int ok, const char *msg) {
	if (!ok) @throw [NSException exceptionWithName:@"MenubarStatusTest" reason:@(msg) userInfo:nil];
}
static const char *resolvedRuntime(void) {
	NSString *sibling;
	if (runtimePath && !access(runtimePath, R_OK)) return runtimePath;
	sibling = [[@(runtimePath ? runtimePath : "") stringByDeletingLastPathComponent]
	    stringByAppendingPathComponent:@"menubar-status.dylib"];
	return access(sibling.UTF8String, R_OK) == 0 ? sibling.UTF8String : runtimePath;
}
static const char *invoke(const char *command, const char *argument) {
	const char *path = resolvedRuntime();
	void *lib = dlopen(path, RTLD_NOW | RTLD_NOLOAD);
	Call entry; const char *reply;
	if (!lib && dlopen(path, RTLD_NOW | RTLD_LOCAL)) lib = dlopen(path, RTLD_NOW | RTLD_NOLOAD);
	if (!lib) return "ERROR: fixture runtime load failed.";
	entry = (Call)dlsym(lib, "mkd_menubar_status_call");
	reply = entry ? entry(command, argument) : "ERROR: fixture entry missing.";
	dlclose(lib);
	return reply;
}
static NSDictionary *itemState(NSStatusItem *item) {
	void *lib = dlopen(resolvedRuntime(), RTLD_NOW | RTLD_LOCAL);
	NSDictionary *(*state)(NSStatusItem *) = (NSDictionary *(*)(NSStatusItem *))dlsym(lib, "mkd_status_lifecycle_state");
	NSDictionary *result = state ? state(item) : nil;
	if (lib) dlclose(lib);
	return result;
}
static int itemRegistered(NSStatusItem *item) {
	Class local = objc_getClass("NSLocalStatusItem"), scene = objc_getClass("NSSceneStatusItem");
	if (local && [item isKindOfClass:local]) {
		Ivar cgs = class_getInstanceVariable(local, "_cgsItem");
		return [[(cgs ? object_getIvar(item, cgs) : nil) valueForKey:@"installed"] boolValue];
	}
	if (scene && [item isKindOfClass:scene]) {
		Ivar idv = class_getInstanceVariable(scene, "_sceneIdentifier"), hv = class_getInstanceVariable(scene, "_scene");
		return (idv && object_getIvar(item, idv)) || (hv && object_getIvar(item, hv));
	}
	return 0;
}

@interface StatusAction : NSObject
- (void)invoke:(id)sender;
@end
@implementation StatusAction
- (void)invoke:(id)sender { (void)sender; ++actions; }
@end

@interface SceneProbeView : NSView
@property(copy) NSString *sceneIdentifier;
@end
@implementation SceneProbeView
- (BOOL)isAccessibilityElement { return YES; }
- (NSAccessibilityRole)accessibilityRole { return NSAccessibilityMenuBarItemRole; }
- (NSString *)accessibilityIdentifier { return self.sceneIdentifier; }
- (BOOL)accessibilityPerformPress { return YES; }
@end

@interface KVOSink : NSObject
@end
@implementation KVOSink
- (void)observeValueForKeyPath:(NSString *)p ofObject:(id)o change:(NSDictionary *)c context:(void *)ctx { (void)p; (void)o; (void)c; (void)ctx; }
@end

@interface CustomStatusView : NSView
@property unsigned clicks, rightPresses, enters, exits, scrolls;
@property CGFloat lastDelta;
@property BOOL inputWasCurrent, trackRelease, releaseInside, currentEventMatches;
@property NSPoint pressedAt;
@property BOOL ownedTray, windowlessTray, alternate, failUpdate, failDraw;
@end

@implementation CustomStatusView
- (void)rightMouseDown:(NSEvent *)e { ++self.rightPresses; self.inputWasCurrent = NSApp.currentEvent == e; self.pressedAt = [self convertPoint:e.locationInWindow fromView:nil]; }
- (void)mouseEntered:(NSEvent *)e { ++self.enters; self.inputWasCurrent = NSApp.currentEvent == e; }
- (void)mouseExited:(NSEvent *)e { ++self.exits; self.inputWasCurrent = NSApp.currentEvent == e; }
- (void)scrollWheel:(NSEvent *)e { ++self.scrolls; self.lastDelta = e.scrollingDeltaY; self.inputWasCurrent = NSApp.currentEvent == e; }
- (BOOL)mkdOwnTrayView { return self.ownedTray; }
- (BOOL)mkdWindowlessTrayView { return self.windowlessTray; }
- (BOOL)wantsUpdateLayer { return self.windowlessTray; }
- (BOOL)acceptsFirstMouse:(NSEvent *)e { (void)e; return YES; }
- (void)updateLayer {
	if (self.failUpdate) [NSException raise:@"FixtureRenderFailure" format:@"updateLayer"];
	if (self.windowlessTray) self.layer.backgroundColor = (self.alternate ? NSColor.blueColor : NSColor.redColor).CGColor;
}
- (void)drawRect:(NSRect)dirty {
	(void)dirty;
	if (!self.windowlessTray && !self.ownedTray && self.alternate) { [NSColor.blueColor setFill]; NSRectFill(self.bounds); }
}
- (void)displayRectIgnoringOpacity:(NSRect)r inContext:(NSGraphicsContext *)c {
	if (self.failDraw) [NSException raise:@"FixtureRenderFailure" format:@"displayRect"];
	[super displayRectIgnoringOpacity:r inContext:c];
}
- (void)mouseDown:(NSEvent *)e {
	NSEvent *up; NSPoint pt;
	++self.clicks; self.pressedAt = [self convertPoint:e.locationInWindow fromView:nil];
	if (!self.trackRelease) return;
	self.currentEventMatches = NSEqualPoints(NSApp.currentEvent.locationInWindow, e.locationInWindow);
	up = [NSApp nextEventMatchingMask:NSEventMaskLeftMouseUp
	    untilDate:[NSDate dateWithTimeIntervalSinceNow:1] inMode:NSEventTrackingRunLoopMode dequeue:YES];
	pt = [self convertPoint:up.locationInWindow fromView:nil];
	self.releaseInside = up && pt.x >= NSMinX(self.bounds) && pt.x < NSMaxX(self.bounds) &&
	    pt.y > NSMinY(self.bounds) && pt.y <= NSMaxY(self.bounds);
}
@end

static void pumpUntil(const char *phase, BOOL (^done)(void)) {
	if (!test_pump_app_until(done, 5.0)) {
		char msg[1024];
		snprintf(msg, sizeof(msg), "timed out waiting for %s: %s",
		    phase ? phase : "run loop work", invoke("verify", ""));
		require(0, msg);
	}
}
static void settle(void) { test_pump_app_for(0.25); }
static unsigned long counter(const char *name) {
	const char *reply = invoke("verify", ""), *p; char key[64];
	snprintf(key, sizeof(key), "%s=", name); p = strstr(reply, key);
	require(p != NULL, "missing counters");
	return strtoul(p + strlen(key), NULL, 10);
}
static IOSurfaceRef recvFrame(mach_port_t receiver, pid_t *owner, uint64_t *identity, const char *ctx, uint64_t matchId, size_t width) {
	__block IOSurfaceRef got = NULL;
	pumpUntil(ctx ? ctx : "pixel frame", ^BOOL {
		IOSurfaceRef next = NULL;
		while (mkd_status_receive_pixels(receiver, 0, owner, identity, &next, NULL) == KERN_SUCCESS) {
			if (!width || ((!matchId || *identity == matchId) && IOSurfaceGetWidth(next) == width)) {
				if (got) CFRelease(got);
				got = next;
				if (!width) break;
			} else CFRelease(next);
		}
		return got != NULL;
	});
	return got;
}
static NSString *slotPayload(uint64_t wid, NSRect frame, BOOL visible, CGFloat scale, id cell, BOOL drawn) {
	NSMutableDictionary *d = [@{@"window": @(wid), @"frame": NSStringFromRect(frame), @"visible": @(visible), @"scale": @(scale)} mutableCopy];
	if (cell) d[@"cell"] = cell;
	if (drawn) d[@"drawn"] = @YES;
	return mkd_remote_encode(@[d]);
}

struct StatusFixture { mach_port_t receiver; void *library; NSString *directory; int closeLib; };
static void setupFixture(struct StatusFixture *fix, int withRecv, int closeOnExit) {
	fix->receiver = MACH_PORT_NULL; fix->library = NULL; fix->directory = nil; fix->closeLib = closeOnExit;
	if (withRecv)
		require(mkd_status_pixels_listen([mkd_remote_channel("org.makde.panel.status-pixels") UTF8String],
		    &fix->receiver) == KERN_SUCCESS, "fixture receiver registration failed");
	fix->library = dlopen(resolvedRuntime(), RTLD_NOW | RTLD_LOCAL);
	require(fix->library != NULL, "status runtime load failed");
	fix->directory = test_mkdtemp_ns();
	test_write_bar_json(fix->directory, @{@"location": @"top", @"thickness": @48, @"integrated": @YES, @"customViews": @YES});
}
static void cleanupFixture(struct StatusFixture *fix) {
	invoke("restore", "");
	if (fix->receiver != MACH_PORT_NULL) { mkd_status_pixels_close(fix->receiver); fix->receiver = MACH_PORT_NULL; }
	if (fix->closeLib && fix->library) { dlclose(fix->library); fix->library = NULL; }
	if (fix->directory) { [NSFileManager.defaultManager removeItemAtPath:fix->directory error:nil]; fix->directory = nil; }
}
static unsigned long surfaceInk(IOSurfaceRef f, size_t *topPtr) {
	const unsigned char *p; size_t row, fy, fx; unsigned long sum = 0;
	IOSurfaceLock(f, kIOSurfaceLockReadOnly, NULL);
	p = (const unsigned char *)IOSurfaceGetBaseAddress(f); row = IOSurfaceGetBytesPerRow(f); *topPtr = SIZE_MAX;
	for (fy = 0; fy < IOSurfaceGetHeight(f); fy++)
		for (fx = 0; fx < IOSurfaceGetWidth(f); fx++)
			if (p[fy * row + fx * 4 + 3]) {
				sum += p[fy * row + fx * 4] + p[fy * row + fx * 4 + 1] + p[fy * row + fx * 4 + 2];
				if (*topPtr == SIZE_MAX) *topPtr = fy;
			}
	IOSurfaceUnlock(f, kIOSurfaceLockReadOnly, NULL);
	return sum;
}

static void testHiddenItemOnly(void) {
	struct StatusFixture fix;
	NSStatusItem *item; CustomStatusView *view; NSWindow *window;
	setupFixture(&fix, 1, 0);
	item = [NSStatusBar.systemStatusBar statusItemWithLength:22];
	item.autosaveName = [NSString stringWithFormat:@"mkd-hidden-test-%d", getpid()];
	view = [[CustomStatusView alloc] initWithFrame:NSMakeRect(0, 0, 22, 22)];
	view.ownedTray = YES; view.windowlessTray = YES;
	test_status_set_view(item, view);
	window = object_getIvar(item, class_getInstanceVariable(NSStatusItem.class, "_fWindow"));
	item.visible = NO; settle(); [window orderOut:nil]; window.contentView = nil;
	require(window && !window.visible, "hidden fixture still visible");
	@try {
		require(strncmp(invoke("set", fix.directory.UTF8String), "ERROR", 5), "hidden status set failed");
		require(itemState(item) && window.windowNumber == -1 && !item.visible, "hidden item kept native backing or changed visibility");
		item.visible = YES; settle();
		require(window.windowNumber == -1 && !itemRegistered(item), "show recreated native registration");
		item.visible = NO;
		require(strncmp(invoke("restore", ""), "ERROR", 5), "hidden restoration failed");
		require(test_status_get_view(item) == view &&
		    object_getIvar(item, class_getInstanceVariable(NSStatusItem.class, "_fWindow")) && !item.visible,
		    "hidden restoration changed view or visibility");
	} @finally {
		cleanupFixture(&fix); item.visible = YES; [NSStatusBar.systemStatusBar removeStatusItem:item];
	}
	puts("PASS: preexisting hidden item retires backing, rejects recreation and restores view and visibility");
}

static void testWindowlessTrayOnly(void) {
	struct StatusFixture fix;
	NSStatusItem *item, *plain = nil; CustomStatusView *view; NSWindow *native; NSView *parent;
	NSRect saved; NSLayoutConstraint *fixed; NSSet *before; KVOSink *sink = nil;

	setupFixture(&fix, 1, 0);
	item = [NSStatusBar.systemStatusBar statusItemWithLength:NSVariableStatusItemLength];
	item.visible = YES;
	view = [[CustomStatusView alloc] initWithFrame:NSMakeRect(0, 0, 22, 22)];
	view.ownedTray = YES; view.windowlessTray = YES;
	test_status_set_view(item, view);
	native = view.window; parent = view.superview; saved = view.frame;
	require(native && parent, "fixture native item missing");
	fixed = [view.heightAnchor constraintEqualToConstant:22]; fixed.active = YES;
	before = [NSSet setWithArray:NSApp.windows];
	@try {
		uint64_t ownedIdentity, customIdentity, plainIdentity;
		NSString *layout, *customPress, *accessibleIdentity, *down, *up, *rightDown, *rightUp;
		IOSurfaceRef surface = NULL, frame;
		__block pid_t owner = 0; __block uint64_t identity = 0;
		const unsigned char *bytes, *painted, *cellPixels;
		unsigned failed, failures, idleRenders, cellRenders, clicked, acted, accessibleActions, panelRenders;
		size_t centre, top, frameWidth, first, last, y, x, it;
		int blue;
		CGFloat customWidth, customCell, customScale, plainWidth, scale, wider, plainCell;
		__block CGFloat expectedPlainWidth;
		NSString *(^cellSlot)(id), *(^plainSlot)(CGFloat);
		IOSurfaceRef (^plainFrame)(const char *);
		NSEvent *previousEvent;
		static const unsigned types[] = {3u, 8u, 9u, 22u};
		StatusAction *target; NSButton *button; NSView *wrapper, *wrapperParent; NSWindow *plainNative;
		Class buttonClass; NSSet *plainBefore; NSDictionary *plainState; unsigned long plainInk;
		const char *axReply; __block NSString *trayMessage = nil; id trayObserver;

		require(strncmp(invoke("set", fix.directory.UTF8String), "ERROR", 5), "windowless status set failed");
		ownedIdentity = [itemState(item)[@"identity"] unsignedLongLongValue];
		require(ownedIdentity > UINT32_MAX, "owned identity depends on a native model window");
		layout = [NSString stringWithFormat:@"%d 1000 800 48 1", getpid()];
		invoke("remote-status-layout", layout.UTF8String);
		invoke("remote-layout", slotPayload(ownedIdentity, NSZeroRect, NO, native.backingScaleFactor, nil, NO).UTF8String);
		@try {
			surface = recvFrame(fix.receiver, &owner, &identity, "initial owned tray frame", 0, 0);
		} @catch (NSException *ex) {
			fprintf(stderr, "first frame: view=%s frame=%s window=%p\n%s", object_getClassName(view),
			    NSStringFromRect(view.frame).UTF8String, (__bridge void *)view.window, invoke("verify", ""));
			@throw;
		}
		require(surface && owner == getpid() && identity == ownedIdentity && !view.window && !view.superview &&
		    !itemRegistered(item) && !object_getIvar(item, class_getInstanceVariable(NSStatusItem.class, "_fWindow")),
		    "owner surface missing, identity changed, or native model kept");
		item.visible = NO; settle(); item.visible = YES; settle();
		require(!itemRegistered(item), "showing a converted item registered it again");
		@try {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
			[view lockFocus]; [view unlockFocus];
#pragma clang diagnostic pop
		} @catch (NSException *ex) { require(0, "converted view lockFocus threw"); }
		require(!fixed.active && view.translatesAutoresizingMaskIntoConstraints &&
		    NSWidth(view.frame) == 30 && NSHeight(view.frame) == 48 &&
		    IOSurfaceGetWidth(surface) == (size_t)ceil(30 * native.backingScaleFactor), "windowless KDE cell geometry or scale differs");
		CFRelease(surface);
		invoke("remote-layout", slotPayload(ownedIdentity, NSMakeRect(970, 800, 30, 48), YES, native.backingScaleFactor, nil, NO).UTF8String);
		[view setNeedsDisplay:YES]; settle();
		require(mkd_status_receive_pixels(fix.receiver, 0, &owner, &identity, &surface, NULL) == MACH_RCV_TIMED_OUT,
		    "unchanged pixels were republished");
		view.alternate = YES; [view setNeedsDisplay:YES];
		surface = recvFrame(fix.receiver, &owner, &identity, "changed owned tray frame", 0, 0);
		require(surface && IOSurfaceLock(surface, kIOSurfaceLockReadOnly, NULL) == kIOReturnSuccess, "changed view did not publish/lock");
		bytes = (const unsigned char *)IOSurfaceGetBaseAddress(surface);
		require(bytes[0] == 255 && bytes[2] == 0 && bytes[3] == 255, "changed surface does not contain blue pixels");
		IOSurfaceUnlock(surface, kIOSurfaceLockReadOnly, NULL); CFRelease(surface);
		failed = (unsigned)counter("pixelFailures");
		view.failUpdate = YES; view.alternate = NO; [view setNeedsDisplay:YES]; settle();
		require(counter("pixelFailures") > failed, "throwing updateLayer did not reach the failure path");
		view.failUpdate = NO; [view setNeedsDisplay:YES];
		surface = recvFrame(fix.receiver, &owner, &identity, "recovery frame after updateLayer failure", 0, 0);
		require(surface != NULL, "content change after render failure did not recover"); CFRelease(surface);
		view.alternate = YES; [view setNeedsDisplay:YES];
		CFRelease(recvFrame(fix.receiver, &owner, &identity, "pre-pressure alternate frame", 0, 0));
		test_mach_set_qlimit(fix.receiver, 1);
		view.alternate = NO; [view setNeedsDisplay:YES]; settle();
		failures = (unsigned)counter("pixelFailures");
		view.alternate = YES; [view setNeedsDisplay:YES];
		pumpUntil("queue-pressure pixel failure counter", ^BOOL { return counter("pixelFailures") > failures; });
		require(mkd_status_receive_pixels(fix.receiver, 0, &owner, &identity, &surface, NULL) == KERN_SUCCESS,
		    "queued frame missing during pressure test");
		CFRelease(surface);
		surface = recvFrame(fix.receiver, &owner, &identity, "queue-pressure retry frame", 0, 0);
		require(surface != NULL, "queue-pressure retry did not publish the latest frame"); CFRelease(surface);
		idleRenders = (unsigned)counter("pixelRenders"); settle();
		require(counter("pixelRenders") == idleRenders && [[NSSet setWithArray:NSApp.windows] isSubsetOfSet:before] &&
		    strstr(invoke("verify", ""), "sourceContexts=0") != NULL, "idle renders or source window/context leaked");
		invoke("restore", "");
		require(view.window == native && native.windowNumber > 0 && fixed.active && NSEqualRects(view.frame, saved),
		    "windowless owner restoration differs");
		native = view.window; parent = view.superview;
		require(itemRegistered(item), "restored item is not registered with WindowServer again");

		view.ownedTray = NO; view.windowlessTray = NO; view.alternate = NO; view.layer.backgroundColor = nil;
		sink = [KVOSink new]; [view addObserver:sink forKeyPath:@"alternate" options:0 context:NULL];
		require(strncmp(invoke("set", fix.directory.UTF8String), "ERROR", 5), "custom status set failed");
		customIdentity = [itemState(item)[@"identity"] unsignedLongLongValue];
		require(customIdentity > UINT32_MAX, "custom identity depends on a native model window");
		invoke("remote-status-layout", layout.UTF8String);
		invoke("remote-layout", slotPayload(customIdentity, NSMakeRect(970, 800, 30, 48), YES, native.backingScaleFactor, nil, NO).UTF8String);
		surface = recvFrame(fix.receiver, &owner, &identity, "custom frame", 0, 0);
		require(counter("raster") == 1 && !view.window && !view.superview && NSHeight(view.bounds) == NSHeight(saved),
		    "third-party custom view conversion or height differs");
		CFRelease(surface);

		view.alternate = YES; [view setNeedsDisplay:YES];
		surface = recvFrame(fix.receiver, &owner, &identity, "custom repaint", 0, 0);
		require(IOSurfaceLock(surface, kIOSurfaceLockReadOnly, NULL) == kIOReturnSuccess, "custom repaint lock failed");
		painted = (const unsigned char *)IOSurfaceGetBaseAddress(surface);
		centre = (IOSurfaceGetHeight(surface) / 2) * IOSurfaceGetBytesPerRow(surface);
		blue = painted[centre] == 255 && painted[centre + 2] == 0 && painted[centre + 3] == 255;
		IOSurfaceUnlock(surface, kIOSurfaceLockReadOnly, NULL); CFRelease(surface);
		require(blue, "custom drawRect: repaint did not reach the panel");
		failed = (unsigned)counter("pixelFailures");
		view.failDraw = YES; view.alternate = NO; [view setNeedsDisplay:YES]; settle();
		require(counter("pixelFailures") > failed, "throwing render did not reach the failure path");
		view.failDraw = NO; [view setNeedsDisplay:YES];
		surface = recvFrame(fix.receiver, &owner, &identity, "recovery frame after drawRect failure", 0, 0);
		require(surface != NULL, "content change after drawing exception did not recover"); CFRelease(surface);
		view.alternate = NO;

		customWidth = NSWidth(view.frame); customCell = customWidth + 10; customScale = native.backingScaleFactor;
		cellSlot = ^NSString *(id cell) { return slotPayload(customIdentity, NSMakeRect(970, 800, customCell, 48), YES, customScale, cell, NO); };
		invoke("remote-layout", cellSlot(NSStringFromSize(NSMakeSize(customCell, 48))).UTF8String);
		CFRelease(recvFrame(fix.receiver, &owner, &identity, "custom cell", 0, (size_t)ceil(customCell * customScale)));
		require(NSWidth(view.frame) == customWidth, "a host cell resized a custom view");
		cellRenders = (unsigned)counter("pixelRenders");
		invoke("remote-layout", cellSlot(@"{-4, 48}").UTF8String);
		invoke("remote-layout", cellSlot(@7).UTF8String);
		invoke("remote-layout", cellSlot(nil).UTF8String); settle();
		require(counter("pixelRenders") == cellRenders, "a malformed cell changed the item");
		clicked = view.clicks;
		customPress = [NSString stringWithFormat:@"%llu 1 10 24 0 0", customIdentity];
		require(!strncmp(invoke("remote-input", customPress.UTF8String), "PASS:", 5) && view.clicks == clicked + 1 &&
		    view.pressedAt.x == 10 - round(5 * customScale) / customScale && view.pressedAt.y == NSMidY(view.bounds),
		    "custom remote-input failed or missed where custom view is drawn");
		previousEvent = NSApp.currentEvent;
		for (it = 0; it < TEST_LEN(types); ++it) {
			NSString *input = [NSString stringWithFormat:@"%llu %u 10 24 1.25 -2.5", customIdentity, types[it]];
			require(!strncmp(invoke("remote-input", input.UTF8String), "PASS:", 5) &&
			    view.inputWasCurrent && NSApp.currentEvent == previousEvent, "custom event delivery/currentEvent failed");
		}
		require(view.rightPresses == 1 && view.enters == 1 && view.exits == 1 && view.scrolls == 1 &&
		    fabs(view.lastDelta + 2.5) < 0.001 &&
		    view.pressedAt.x == 10 - round(5 * customScale) / customScale && view.pressedAt.y == NSMidY(view.bounds),
		    "custom event routing, scroll delta, or right press coords failed");
		[view removeObserver:sink forKeyPath:@"alternate"]; sink = nil;
		[NSNotificationCenter.defaultCenter postNotificationName:NSWindowWillCloseNotification object:native];
		require(!native.visible && !view.window && native.windowNumber == -1, "raster close recreated its retired source");
		[native orderFrontRegardless]; settle();
		require(!view.window && native.windowNumber == -1, "retained raster recreated native backing");
		invoke("restore", "");
		require(view.window == native && view.superview == parent && fixed.active, "custom view restoration differs");

		plain = [NSStatusBar.systemStatusBar statusItemWithLength:NSVariableStatusItemLength];
		plain.visible = YES; plain.button.title = @"Plain";
		target = [StatusAction new]; plain.button.target = target; plain.button.action = @selector(invoke:);
		settle();
		button = plain.button; wrapper = button.superview; wrapperParent = wrapper.superview;
		plainNative = button.window; buttonClass = object_getClass(button);
		require(plainNative && wrapperParent && wrapper.subviews.count == 1, "fixture plain item missing");
		plainWidth = NSWidth(wrapper.frame); scale = plainNative.backingScaleFactor;
		plainBefore = [NSSet setWithArray:NSApp.windows];
		require(strncmp(invoke("set", fix.directory.UTF8String), "ERROR", 5), "plain button set failed");
		plainState = itemState(plain); require(plainState != nil, "lifecycle state entry unavailable");
		plainIdentity = [plainState[@"identity"] unsignedLongLongValue];
		require(plainIdentity > UINT32_MAX, "plain item identity depends on its native window");
		wrapper = plainState[@"root"];
		invoke("remote-status-layout", layout.UTF8String);
		expectedPlainWidth = plainWidth;
		plainSlot = ^NSString *(CGFloat width) {
			expectedPlainWidth = width;
			return slotPayload(plainIdentity, NSMakeRect(900, 800, width, 48), YES, scale, NSStringFromSize(NSMakeSize(width, 48)), NO);
		};
		invoke("remote-layout", plainSlot(plainWidth).UTF8String);
		plainFrame = ^IOSurfaceRef(const char *phase) { return recvFrame(fix.receiver, &owner, &identity, phase, plainIdentity, (size_t)ceil(expectedPlainWidth * scale)); };
		frame = plainFrame("initial plain button frame");
		require(!wrapper.superview && !button.window && [[NSSet setWithArray:NSApp.windows] isSubsetOfSet:plainBefore] &&
		    IOSurfaceGetWidth(frame) == (size_t)ceil(plainWidth * scale) && IOSurfaceGetHeight(frame) == (size_t)ceil(48 * scale),
		    "plain button kept parent/window or cell size differs");
		top = 0; plainInk = surfaceInk(frame, &top);
		require(plainInk > 0 && top >= (size_t)(12 * scale), "plain button is not drawn centred in its cell");
		CFRelease(frame);
		require(!itemRegistered(plain), "a windowless plain button is still registered with WindowServer");
		accessibleIdentity = @(plainIdentity).stringValue; accessibleActions = actions;
		button.enabled = NO;
		require(!strncmp(invoke("remote-ax", accessibleIdentity.UTF8String), "ERROR:", 6) && actions == accessibleActions, "disabled accessibility action ran");
		button.enabled = YES;
		axReply = invoke("remote-ax", accessibleIdentity.UTF8String);
		if (strncmp(axReply, "PASS:", 5)) fprintf(stderr, "accessibility reply: %s", axReply);
		require(!strncmp(axReply, "PASS:", 5), "accessibility press was refused after enabling");
		pumpUntil("accessibility press action after enable", ^BOOL { return actions == accessibleActions + 1; });
		require(!strncmp(invoke("remote-ax", "0 invalid"), "ERROR:", 6) && actions == accessibleActions + 1, "malformed accessibility identity acted");
		plain.visible = NO; settle();
		require(!strncmp(invoke("remote-ax", accessibleIdentity.UTF8String), "ERROR:", 6), "hidden item accepted accessibility action");
		plain.visible = YES; settle();
		require(!strncmp(invoke("remote-ax", accessibleIdentity.UTF8String), "PASS:", 5), "accessibility press was refused after showing");
		pumpUntil("accessibility press action after show", ^BOOL { return actions == accessibleActions + 2; });

		acted = actions;
		down = [NSString stringWithFormat:@"%ld 1 10 24 1 0", (long)plainIdentity];
		up = [NSString stringWithFormat:@"%ld 2 10 24 1.1 0", (long)plainIdentity];
		plain.visible = NO; settle();
		require(!strncmp(invoke("remote-input", down.UTF8String), "ERROR:", 6) && !strncmp(invoke("remote-input", up.UTF8String), "ERROR:", 6) && actions == acted,
		    "hidden item accepted queued pointer input");
		plain.visible = YES; settle();
		invoke("remote-layout", slotPayload(plainIdentity, NSZeroRect, NO, scale, nil, NO).UTF8String);
		require(!strncmp(invoke("remote-input", down.UTF8String), "ERROR:", 6) && !strncmp(invoke("remote-input", up.UTF8String), "ERROR:", 6) && actions == acted,
		    "withdrawn slot accepted queued pointer input");
		invoke("remote-layout", plainSlot(NSWidth(wrapper.frame)).UTF8String);
		require(!strncmp(invoke("remote-input", down.UTF8String), "PASS:", 5), "withdrawal fixture press failed");
		invoke("remote-layout", slotPayload(plainIdentity, NSZeroRect, NO, scale, nil, NO).UTF8String);
		invoke("remote-layout", plainSlot(NSWidth(wrapper.frame)).UTF8String);
		require(!strncmp(invoke("remote-input", up.UTF8String), "PASS:", 5) && actions == acted, "withdrawn press survived slot recreation");
		require(!strncmp(invoke("remote-input", down.UTF8String), "PASS:", 5) && actions == acted, "plain button press failed or acted early");
		require(!button.isHighlighted && ![button.cell isHighlighted] &&
		    wrapper.layer.sublayers.count <= 1 &&
		    (!wrapper.layer.sublayers.count || wrapper.layer.sublayers[0] == button.layer),
		    "plain button created duplicate native or CALayer active state");
		frame = plainFrame("plain button active press frame"); require(surfaceInk(frame, &top) > plainInk, "a held plain button is not drawn with Icon.active"); CFRelease(frame);
		require(!strncmp(invoke("remote-input", up.UTF8String), "PASS:", 5) && actions == acted + 1, "plain button release did not send its action once");
		frame = plainFrame("plain button release frame"); require(surfaceInk(frame, &top) == plainInk, "Icon.active stayed on after release"); CFRelease(frame);

		rightDown = [NSString stringWithFormat:@"%ld 3 10 24 2 0", (long)plainIdentity];
		rightUp = [NSString stringWithFormat:@"%ld 4 10 24 2.1 0", (long)plainIdentity];
		invoke("remote-input", rightDown.UTF8String); invoke("remote-input", rightUp.UTF8String);
		require(actions == acted + 1, "a right press acted without a right-mouse mask");
		[button sendActionOn:NSEventMaskLeftMouseUp | NSEventMaskRightMouseUp];
		invoke("remote-input", rightDown.UTF8String); invoke("remote-input", rightUp.UTF8String);
		require(actions == acted + 2, "a right release did not act with a right-mouse mask");
		while (mkd_status_receive_pixels(fix.receiver, 0, &owner, &identity, &frame, NULL) == KERN_SUCCESS) CFRelease(frame);

		plain.button.title = @"Plain and longer"; settle();
		wider = NSWidth(wrapper.frame); require(wider > plainWidth, "a windowless plain button did not follow its title's length");
		invoke("remote-layout", plainSlot(wider).UTF8String);
		frame = plainFrame("wider plain button frame"); require(IOSurfaceGetWidth(frame) == (size_t)ceil(wider * scale), "a wider plain button kept its old cell"); CFRelease(frame);

		plainCell = ceil(wider) + 16; expectedPlainWidth = plainCell;
		invoke("remote-layout", slotPayload(plainIdentity, NSMakeRect(900, 800, plainCell, 48), YES, scale,
		    NSStringFromSize(NSMakeSize(plainCell, 48)), NO).UTF8String);
		frame = plainFrame("centered plain button host cell frame"); frameWidth = IOSurfaceGetWidth(frame); first = SIZE_MAX; last = 0;
		IOSurfaceLock(frame, kIOSurfaceLockReadOnly, NULL);
		cellPixels = (const unsigned char *)IOSurfaceGetBaseAddress(frame);
		for (y = 0; y < IOSurfaceGetHeight(frame); y++)
			for (x = 0; x < frameWidth; x++)
				if (cellPixels[y * IOSurfaceGetBytesPerRow(frame) + x * 4 + 3]) {
					if (x < first) first = x;
					if (x > last) last = x;
				}
		IOSurfaceUnlock(frame, kIOSurfaceLockReadOnly, NULL); CFRelease(frame);
		require(frameWidth == (size_t)ceil(plainCell * scale) && first != SIZE_MAX && first >= (size_t)(7 * scale) &&
		    labs((long)first - (long)(frameWidth - 1 - last)) <= (long)ceil(scale) + 1, "plain button ignored or not centred in its host cell");

		trayObserver = [NSDistributedNotificationCenter.defaultCenter
		    addObserverForName:mkd_remote_channel("org.makde.panel.tray-surfaces") object:nil
		    queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *note) { trayMessage = note.object; }];
		objc_setAssociatedObject(button, sel_registerName("mkdTrayApplet"), @"keyboard", OBJC_ASSOCIATION_RETAIN_NONATOMIC);
		[button setNeedsDisplay:YES];
		pumpUntil("tray-surfaces keyboard applet announcement", ^BOOL { return [trayMessage containsString:@"\"applet\":\"keyboard\""]; });
		[NSDistributedNotificationCenter.defaultCenter removeObserver:trayObserver];
		invoke("remote-layout", slotPayload(plainIdentity, NSMakeRect(900, 800, wider, 48), YES, scale, nil, YES).UTF8String); settle();
		panelRenders = (unsigned)counter("pixelRenders");
		plain.button.title = @"Plain"; settle();
		require(counter("pixelRenders") == panelRenders && strstr(invoke("verify", ""), "=panel") != NULL, "a panel-drawn plain button still renders");
		objc_setAssociatedObject(button, sel_registerName("mkdTrayApplet"), nil, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
		{
			NSPopover *pop = [NSPopover new];
			NSViewController *pvc = [NSViewController new];
			pop.animates = YES;
			pvc.view = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 120, 80)];
			pop.contentViewController = pvc;
			[pop showRelativeToRect:button.bounds ofView:button preferredEdge:NSRectEdgeMinY];
			require(!pop.animates && pvc.view.window && pvc.view.window.level == kCGStatusWindowLevel + 2,
			    "non-applet tray NSPopover did not suppress animation or raise level");
			[pop close];
			settle();
			require(pop.animates, "NSPopoverDidCloseNotification did not restore animates");
		}
		invoke("restore", "");
		require(button.window && button.window != plainNative && plain.button == button && object_getClass(button) == buttonClass &&
		    !strncmp(invoke("remote-ax", accessibleIdentity.UTF8String), "ERROR:", 6) && !wrapper.appearance && itemRegistered(plain),
		    "plain button restoration differs or kept panel state");
		require(strncmp(invoke("set", fix.directory.UTF8String), "ERROR", 5), "plain close fixture set failed");
		[NSStatusBar.systemStatusBar removeStatusItem:plain]; plain = nil;
		invoke("refresh", "");
		require(!strncmp(invoke("remote-ax", accessibleIdentity.UTF8String), "ERROR:", 6), "removed item accepted a stale accessibility request");
		invoke("restore", "");
	} @finally {
		if (sink) [view removeObserver:sink forKeyPath:@"alternate"];
		if (plain) [NSStatusBar.systemStatusBar removeStatusItem:plain];
		cleanupFixture(&fix);
		[NSStatusBar.systemStatusBar removeStatusItem:item];
	}
	puts("PASS: windowless owned, custom and plain-button status items publish changed IOSurfaces, "
	    "suppress identical pixels, create no source window/context, judge presses and restore their native parents and constraints");
}

static int countHostedPanelClasses(void) {
	int total = objc_getClassList(NULL, 0), i, found = 0;
	__unsafe_unretained Class *classes = total > 0 ?
	    (__unsafe_unretained Class *)calloc((size_t)total, sizeof(*classes)) : NULL;
	if (!classes) return 0;
	total = objc_getClassList(classes, total);
	for (i = 0; i < total; i++)
		if (!strncmp(class_getName(classes[i]), "MKDHostedPanel",
		             sizeof("MKDHostedPanel") - 1)) ++found;
	free(classes);
	return found;
}

static void testBottomPopups(BOOL livePopups) {
	struct StatusFixture fix;
	Class modCls = objc_getClass("ControlCenterApp.ModuleWindow");
	NSStatusItem *item = nil, *item2 = nil;
	CustomStatusView *view = nil, *view2 = nil;
	NSWindow *native = nil, *modWin = nil, *modWin2 = nil, *modWin3 = nil;
	NSView *card = nil, *card2 = nil, *card3 = nil;
	NSPopover *popover = nil;
	NSViewController *vc = nil;
	__block uint64_t identity = 0;
	uint64_t identity2 = 0;
	CGRect scr = NSScreen.mainScreen.frame;
	CGRect slot = CGRectMake(CGRectGetMinX(scr) + 900, CGRectGetMinY(scr) + 8, 52, 40);
	CGRect slot2 = CGRectMake(CGRectGetMinX(scr) + 840, CGRectGetMinY(scr) + 8, 52, 40);
	CGFloat pedge = CGRectGetMinY(scr) + 56;
	NSString *payload, *down, *up;
	NSWindow *anchor = nil;
	id popObs = nil;
	__block unsigned popOpens = 0, popCloses = 0;

	if (!modCls) {
		modCls = objc_allocateClassPair(NSWindow.class, "ControlCenterApp.ModuleWindow", 0);
		require(modCls != Nil, "cannot allocate ModuleWindow test class");
		objc_registerClassPair(modCls);
	}
	setupFixture(&fix, 1, 1);
	test_write_bar_json(fix.directory, @{@"location": @"bottom", @"thickness": @48, @"integrated": @YES, @"customViews": @YES});
	item = [NSStatusBar.systemStatusBar statusItemWithLength:30];
	item.visible = YES;
	view = [[CustomStatusView alloc] initWithFrame:NSMakeRect(0, 0, 30, 22)];
	test_status_set_view(item, view);
	if (livePopups) {
		item2 = [NSStatusBar.systemStatusBar statusItemWithLength:30];
		item2.visible = YES;
		view2 = [[CustomStatusView alloc] initWithFrame:NSMakeRect(0, 0, 30, 22)];
		test_status_set_view(item2, view2);
	}
	settle();
	native = view.window;
	require(native && native.windowNumber > 0, "bottom fixture native window missing");
	popObs = [NSDistributedNotificationCenter.defaultCenter
	    addObserverForName:mkd_remote_channel("org.makde.panel.popup-state") object:nil
	    queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *note) {
		    id d = [note.object isKindOfClass:NSString.class] ? mkd_remote_decode(note.object) : nil;
		    if ([d isKindOfClass:NSDictionary.class] && [d[@"pid"] intValue] == getpid() &&
			[d[@"kind"] isEqual:@"tray"] && [d[@"id"] unsignedLongLongValue] == identity) {
			    if ([d[@"open"] intValue]) ++popOpens;
			    else ++popCloses;
		    }
	    }];
	@try {
		require(strncmp(invoke("set", fix.directory.UTF8String), "ERROR", 5), "bottom fixture set failed");
		identity = [itemState(item)[@"identity"] unsignedLongLongValue];
		require(identity > 0, "bottom fixture item identity missing");
		if (livePopups) {
			identity2 = [itemState(item2)[@"identity"] unsignedLongLongValue];
			require(identity2 > 0 && identity2 != identity, "bottom fixture second item identity missing");
			payload = mkd_remote_encode(@[
				@{
					@"window": @(identity),
					@"frame": NSStringFromRect(slot),
					@"visible": @YES,
					@"scale": @1,
					@"cell": @"{52, 40}",
					@"popup": @(pedge),
					@"popupSpacing": @8
				},
				@{
					@"window": @(identity2),
					@"frame": NSStringFromRect(slot2),
					@"visible": @YES,
					@"scale": @1,
					@"cell": @"{52, 40}",
					@"popup": @(pedge),
					@"popupSpacing": @8
				}
			]);
		} else {
			payload = mkd_remote_encode(@[@{
				@"window": @(identity),
				@"frame": NSStringFromRect(slot),
				@"visible": @YES,
				@"scale": @1,
				@"cell": @"{52, 40}",
				@"popup": @(pedge),
				@"popupSpacing": @8
			}]);
		}
		invoke("remote-layout", payload.UTF8String);

		down = [NSString stringWithFormat:@"%llu 1 26 20 1 0", identity];
		up = [NSString stringWithFormat:@"%llu 2 26 20 1.1 0", identity];
		{
			const char *rep = invoke("remote-input", down.UTF8String);
			if (strncmp(rep, "PASS:", 5)) fprintf(stderr, "bottom press reply: %s", rep);
			require(!strncmp(rep, "PASS:", 5), "bottom press failed");
		}
		require(!strncmp(invoke("remote-input", up.UTF8String), "PASS:", 5), "bottom release failed");

		modWin = [[modCls alloc] initWithContentRect:NSMakeRect(0, 0, 300, 300)
		    styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO];
		modWin.opaque = NO; modWin.backgroundColor = NSColor.clearColor;
		modWin.hasShadow = NO; modWin.ignoresMouseEvents = YES;
		modWin.releasedWhenClosed = NO;
		card = [[NSView alloc] initWithFrame:NSMakeRect(20, 40, 260, 240)];
		[modWin.contentView addSubview:card];
		[modWin setFrameTopLeftPoint:NSMakePoint(CGRectGetMinX(slot), CGRectGetMaxY(slot) + 300)];
		require(fabs(NSMaxY(modWin.frame) - (pedge + 8 + 300 - 40)) < 1.0,
		    "bottom ModuleWindow initial placement missed pedge");

		[card setFrame:NSMakeRect(20, 40, 260, 360)];
		[modWin setFrame:NSMakeRect(NSMinX(modWin.frame), 100, 300, 420) display:NO];
		require(fabs(NSMaxY(modWin.frame) - (pedge + 8 + 420 - 40)) < 1.0,
		    "bottom ModuleWindow setFrame:display: resize did not stay pinned to pedge");

		require(!strncmp(invoke("remote-input", down.UTF8String), "PASS:", 5), "second bottom press failed");
		require(!strncmp(invoke("remote-input", up.UTF8String), "PASS:", 5), "second bottom release failed");
		[native.contentView addSubview:view];
		modWin2 = [[modCls alloc] initWithContentRect:NSMakeRect(0, 400, 280, 260)
		    styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO];
		modWin2.opaque = NO; modWin2.backgroundColor = NSColor.clearColor;
		modWin2.hasShadow = NO; modWin2.ignoresMouseEvents = YES;
		modWin2.releasedWhenClosed = NO;
		card2 = [[NSView alloc] initWithFrame:NSMakeRect(16, 30, 248, 210)];
		[modWin2.contentView addSubview:card2];
		[modWin2 setFrameTopLeftPoint:NSMakePoint(NSMinX(native.frame), NSMinY(native.frame))];
		[view removeFromSuperview];
		require(fabs(NSMaxY(modWin2.frame) - (pedge + 8 + 260 - 30)) < 1.0,
		    "bottom ModuleWindow native frame translation missed pedge");

		require(!strncmp(invoke("remote-input", down.UTF8String), "PASS:", 5), "third bottom press failed");
		require(!strncmp(invoke("remote-input", up.UTF8String), "PASS:", 5), "third bottom release failed");
		modWin3 = [[modCls alloc] initWithContentRect:NSMakeRect(0, 0, 656, 964)
		    styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO];
		modWin3.opaque = NO; modWin3.backgroundColor = NSColor.clearColor;
		modWin3.hasShadow = NO; modWin3.ignoresMouseEvents = YES;
		modWin3.releasedWhenClosed = NO;
		card3 = [[NSView alloc] initWithFrame:NSMakeRect(166.5, 434.5, 304, 496)];
		[modWin3.contentView addSubview:card3];
		[modWin3 orderFront:nil];
		require(modWin3.alphaValue > 0.5 && fabs(NSMinY(modWin3.frame) + 434.5 - (pedge + 8)) < 1.0,
		    "full-height bottom ModuleWindow orderWindow did not pin card bottom or held alpha");

		[modWin3 setFrameOrigin:NSMakePoint(200, 100)];
		require(fabs(NSMinY(modWin3.frame) + 434.5 - (pedge + 8)) < 1.0,
		    "full-height bottom ModuleWindow setFrameOrigin: did not stay pinned to pedge");

		[card3 setFrame:NSMakeRect(166.5, 610.5, 304, 320)];
		require(fabs(NSMinY(modWin3.frame) + 610.5 - (pedge + 8)) < 1.0,
		    "full-height bottom ModuleWindow content subview resize did not stay pinned to pedge");

		[card3 setFrameOrigin:NSMakePoint(150.5, 600.5)];
		require(fabs(NSMinY(modWin3.frame) + 600.5 - (pedge + 8)) < 1.0,
		    "moving content without resizing lost the panel anchor");
		[card3 setFrameOrigin:NSMakePoint(166.5, 610.5)];

		[card3 setHidden:YES];
		[modWin3 setFrameTopLeftPoint:NSMakePoint(0, 900)];
		require(fabs(NSMinY(modWin3.frame) + 610.5 - (pedge + 8)) < 1.0,
		    "full-height bottom ModuleWindow jumped on transient unsettled layout");

		if (livePopups) {
			popover = [NSPopover new];
			popover.animates = YES;
			vc = [NSViewController new];
			vc.view = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 120, 80)];
			popover.contentViewController = vc;
			[popover showRelativeToRect:view.bounds ofView:view preferredEdge:NSRectEdgeMinY];
			for (NSWindow *w in NSApp.windows)
				if (!strncmp(class_getName(w.class), "MKDStatusAnchor_",
				             sizeof("MKDStatusAnchor_") - 1))
					anchor = w;
			require(anchor != nil && fabs(NSMaxY(anchor.frame) - pedge) < 1.0 &&
			    anchor.level == kCGStatusWindowLevel + 2,
			    "bottom NSPopover anchor window did not extend to pedge at status+2 level");
			[popover close];
		}

		{
			CGRect out_b; CGPoint out_p;
			popup_backdrop_extend(CGRectMake(0, 0, 300, 300), CGPointMake(150, 150), CGPointMake(0.5, 0.5), 30.0, 1, &out_b, &out_p);
			require(fabs(out_b.size.height - 330.0) < 0.01 && fabs(out_p.y - 165.0) < 0.01,
			    "popup_backdrop_extend Y-up geometry mismatch");
			require(fabs(popup_top_pad_target(1, 33.5) - 182.0) < 0.01 && fabs(popup_top_pad_target(0, 1.0) - 32.0) < 0.01 &&
			    fabs(popup_top_pad_target(1, 200.0) - 200.0) < 0.01,
			    "popup_top_pad_target mismatch");
		}
		[modWin3 orderOut:nil];
		require(!modWin3.visible, "ModuleWindow orderOut did not hide");
		pumpUntil("popup-state fallback open/close notifications", ^BOOL { return popOpens >= 1 && popCloses >= 1; });
		require(strncmp(invoke("set", fix.directory.UTF8String), "ERROR", 5) &&
		    [itemState(item)[@"identity"] unsignedLongLongValue] == identity,
		    "in-place re-set failed or changed status item identity");
		if (livePopups) {
			NSMenu *menu = [[NSMenu alloc] initWithTitle:@"Pop"];
			NSTimer *tmr;
			unsigned before2 = view2.clicks;
			double clickTs = NSProcessInfo.processInfo.systemUptime + 1.0;
			NSString *down2 = [NSString stringWithFormat:@"%llu 1 26 20 %.6f 0", identity2, clickTs];
			NSString *up2 = [NSString stringWithFormat:@"%llu 2 26 20 %.6f 0", identity2, clickTs + 0.02];
			[menu addItemWithTitle:@"One" action:nil keyEquivalent:@""];
			tmr = [NSTimer timerWithTimeInterval:0.05 repeats:NO block:^(NSTimer *t) {
				(void)t;
				invoke("remote-input", down2.UTF8String);
				invoke("remote-input", up2.UTF8String);
			}];
			[NSRunLoop.currentRunLoop addTimer:tmr forMode:NSRunLoopCommonModes];
			[menu popUpMenuPositioningItem:menu.itemArray.firstObject atLocation:NSMakePoint(0, 0) inView:view];
			pumpUntil("non-menu tray item click replay after popup cancel", ^BOOL { return view2.clicks == before2 + 1; });
			invoke("remote-input", down2.UTF8String);
			invoke("remote-input", up2.UTF8String);
			require(view2.clicks == before2 + 1, "replayed tray click double-fired on duplicate remote-input");
		}
	} @finally {
		if (popObs) [NSDistributedNotificationCenter.defaultCenter removeObserver:popObs];
		if (popover) [popover close];
		if (modWin) [modWin close];
		if (modWin2) [modWin2 close];
		if (modWin3) [modWin3 close];
		cleanupFixture(&fix);
		if (item2) [NSStatusBar.systemStatusBar removeStatusItem:item2];
		if (item) [NSStatusBar.systemStatusBar removeStatusItem:item];
	}
	puts("PASS: bottom panel ModuleWindow placement, resize pinning and NSPopover anchoring");
}

static void testTrackingOnly(void) {
	static const CGFloat ys[] = {0.5, 55.5};
	struct StatusFixture fix;
	NSStatusItem *item = nil;
	CustomStatusView *view = nil;
	NSWindow *native = nil;
	uint64_t identity = 0;
	NSString *layout;
	size_t iy;

	setupFixture(&fix, 1, 1);
	item = [NSStatusBar.systemStatusBar statusItemWithLength:30];
	item.visible = YES;
	view = [[CustomStatusView alloc] initWithFrame:NSMakeRect(0, 0, 30, 22)];
	view.trackRelease = YES;
	test_status_set_view(item, view);
	settle();
	native = view.window;
	require(native && native.windowNumber > 0, "tracking fixture native window missing");
	@try {
		require(strncmp(invoke("set", fix.directory.UTF8String), "ERROR", 5), "tracking fixture set failed");
		require(native.windowNumber == -1 && strstr(invoke("verify", ""), "sourceContexts=0") != NULL &&
		    !countHostedPanelClasses(), "tracking fixture did not stay windowless");
		identity = [itemState(item)[@"identity"] unsignedLongLongValue];
		require(identity > 0, "tracking fixture item identity missing");
		layout = [NSString stringWithFormat:@"%d 1000 800 56 1", getpid()];
		invoke("remote-status-layout", layout.UTF8String);
		invoke("remote-layout", slotPayload(identity, NSMakeRect(900, 800, 52, 56), YES, 1, @"{52, 56}", NO).UTF8String);
		for (iy = 0; iy < TEST_LEN(ys); iy++) {
			NSString *down = [NSString stringWithFormat:@"%llu 1 26 %.1f 1 0", identity, ys[iy]];
			NSString *up = [NSString stringWithFormat:@"%llu 2 26 %.1f 1.1 0", identity, ys[iy]];
			view.currentEventMatches = NO;
			view.releaseInside = NO;
			CFRunLoopPerformBlock(CFRunLoopGetMain(), kCFRunLoopCommonModes, ^{
				require(!strncmp(invoke("remote-input", up.UTF8String), "PASS:", 5), "tracking-loop release failed");
			});
			CFRunLoopWakeUp(CFRunLoopGetMain());
			require(!strncmp(invoke("remote-input", down.UTF8String), "PASS:", 5), "tracking-loop press failed");
			require(view.currentEventMatches && view.releaseInside,
			    "currentEvent or tracking-loop release failed at padding edge");
		}
	} @finally {
		cleanupFixture(&fix);
		if (item) [NSStatusBar.systemStatusBar removeStatusItem:item];
	}
	puts("PASS: windowless currentEvent and tracking-loop release corrected at both padding edges");
	testBottomPopups(NO);
}

static void testSceneOnly(void) {
	Class sceneWindow = objc_getClass("AppKit.NSHostedViewSceneWindow");
	struct StatusFixture fix;
	NSWindow *(^makeScene)(NSString *, BOOL), *scenes[6], *late = nil, *thirdParty = nil;
	SceneProbeView *lateView = nil;
	static const char *ids[] = {"com.apple.menuextra.clock", "com.apple.menuextra.wifi", "com.apple.menuextra.focus"};
	size_t i;
	unsigned long beforeLayouts;
	require(sceneWindow != nil, "AppKit.NSHostedViewSceneWindow missing");
	setupFixture(&fix, 0, 1);
	makeScene = ^NSWindow *(NSString *identifier, BOOL show) {
		NSWindow *w = [[sceneWindow alloc] initWithContentRect:NSMakeRect(-2000, -2000, 24, 24)
		    styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO];
		SceneProbeView *v = [[SceneProbeView alloc] initWithFrame:NSMakeRect(0, 0, 24, 24)];
		w.releasedWhenClosed = NO; v.sceneIdentifier = identifier; [w.contentView addSubview:v];
		if (show) [w orderFrontRegardless];
		return w;
	};
	for (i = 0; i < 3; i++) {
		scenes[i * 2] = makeScene(@(ids[i]), YES);
		scenes[i * 2 + 1] = makeScene(@(ids[i]), NO);
	}
	thirdParty = makeScene(@"com.example.thirdparty.scene", YES);
	[thirdParty.contentView setWantsLayer:YES];
	late = makeScene(nil, YES); lateView = late.contentView.subviews.firstObject;
	@try {
		require(strncmp(invoke("set", fix.directory.UTF8String), "ERROR", 5) &&
		    counter("retiredClocks") == 1 && counter("raster") == 1, "scene status set/counters failed");
		for (i = 0; i < 6; i++) require(!scenes[i].visible, "scene replica stayed visible");
		require(late.visible, "unresolved scene retired early");
		lateView.sceneIdentifier = @"com.apple.menuextra.bluetooth";
		pumpUntil("late-resolved scene retirement", ^BOOL { return !late.visible; });
		test_pump_app_for(0.05);
		beforeLayouts = counter("layouts");
		test_pump_app_for(1.15);
		require(counter("layouts") == beforeLayouts, "scenetimer polled resolved scenes while idle");
		[scenes[0] orderFrontRegardless]; [scenes[0] orderFront:nil]; [scenes[4] orderFrontRegardless];
		require(!scenes[0].visible && !scenes[4].visible, "retired scene replica ordered back in while active");
		invoke("restore", "");
		require(scenes[0].visible && scenes[2].visible && scenes[4].visible && late.visible &&
		    !scenes[1].visible && !scenes[3].visible && !scenes[5].visible, "scene replica restore visibility mismatch");
	} @finally {
		for (i = 0; i < TEST_LEN(scenes); i++) [scenes[i] close];
		if (thirdParty) [thirdParty close];
		[late close]; cleanupFixture(&fix);
	}
	puts("PASS: scene replicas and clock retired and restored cleanly");
}

int main(int argc, char **argv) {
	@autoreleasepool {
		setvbuf(stdout, NULL, _IONBF, 0);
		setenv("MKD_PANEL_CHANNEL", [NSString stringWithFormat:@"test-%d", getpid()].UTF8String, 1);
		if (argc != 3) { fputs("usage: menubar-status-test STATUS.dylib MODE\n", stderr); return 2; }
		runtimePath = argv[1]; test_app_init(0);
		@try {
			if (!strcmp(argv[2], "--hidden-item-only")) testHiddenItemOnly();
			else if (!strcmp(argv[2], "--windowless-tray-only")) testWindowlessTrayOnly();
			else if (!strcmp(argv[2], "--tracking-only")) testTrackingOnly();
			else if (!strcmp(argv[2], "--bottom-popups-live")) testBottomPopups(YES);
			else if (!strcmp(argv[2], "--scene-only")) testSceneOnly();
			else return 2;
			return 0;
		} @catch (NSException *ex) {
			fprintf(stderr, "%s\n", ex.reason.UTF8String); return 1;
		}
	}
}
