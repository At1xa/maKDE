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
#include <dlfcn.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../src/objc.h"
#include "../src/menubar/hosted-panel.h"
#include "../src/menubar/remote.h"
#include "../src/menubar/status-pixels.h"
#include "../src/menubar/status-canvas.h"
#include "../src/menubar/status-view.h"

typedef const char *(*Call)(const char *, const char *);
static const char *runtimePath;
static unsigned actions;

static void
require(int ok, const char *msg)
{
	if (!ok)
		@throw [NSException exceptionWithName:@"MenubarStatusTest"
		    reason:@(msg) userInfo:nil];
}

static const char *
invoke(const char *command, const char *argument)
{
	/* Restore consumes the injected-load reference, so reacquire. */
	void *lib = dlopen(runtimePath, RTLD_NOW | RTLD_NOLOAD);
	Call entry;
	const char *reply;

	if (!lib && dlopen(runtimePath, RTLD_NOW | RTLD_LOCAL))
		lib = dlopen(runtimePath, RTLD_NOW | RTLD_NOLOAD);
	if (!lib)
		return "ERROR: fixture runtime load failed.";
	entry = (Call)dlsym(lib, "mak4_menubar_status_call");
	reply = entry ? entry(command, argument) :
	    "ERROR: fixture entry missing.";
	dlclose(lib);
	return reply;
}

static NSDictionary *
itemState(NSStatusItem *item)
{
	void *lib = dlopen(runtimePath, RTLD_NOW | RTLD_LOCAL);
	NSDictionary *(*state)(NSStatusItem *) = (NSDictionary *(*)(
	    NSStatusItem *))dlsym(lib, "mak4_status_lifecycle_state");
	NSDictionary *result = state ? state(item) : nil;

	if (lib)
		dlclose(lib);
	return result;
}

static int
itemRegistered(NSStatusItem *item)
{
	Class local = objc_getClass("NSLocalStatusItem");
	Class scene;

	if (local && [item isKindOfClass:local]) {
		Ivar cgs = class_getInstanceVariable(local, "_cgsItem");

		return [[(cgs ? object_getIvar(item, cgs) : nil)
		    valueForKey:@"installed"] boolValue];
	}
	scene = objc_getClass("NSSceneStatusItem");
	if (scene && [item isKindOfClass:scene]) {
		Ivar identifier = class_getInstanceVariable(scene,
		    "_sceneIdentifier");
		Ivar hosted = class_getInstanceVariable(scene, "_scene");

		return (identifier && object_getIvar(item, identifier)) ||
		    (hosted && object_getIvar(item, hosted));
	}
	return 0;
}

@interface StatusAction : NSObject
- (void)invoke:(id)sender;
@end

@implementation StatusAction
- (void)invoke:(id)sender
{
	(void)sender;
	++actions;
}
@end

@interface SceneProbeView : NSView
@property(copy) NSString *sceneIdentifier;
@end

@implementation SceneProbeView
- (BOOL)isAccessibilityElement { return YES; }
- (NSAccessibilityRole)accessibilityRole
{
	return NSAccessibilityMenuBarItemRole;
}
- (NSString *)accessibilityIdentifier { return self.sceneIdentifier; }
- (BOOL)accessibilityPerformPress { return YES; }
@end

/*
 * A custom status view records coordinates delivered by hosted tray input.
 * Observes nothing; observing a view gives it a runtime NSKVONotifying_ class,
 * as apps do.
 */
@interface KVOSink : NSObject
@end

@implementation KVOSink
- (void)observeValueForKeyPath:(NSString *)path ofObject:(id)object
    change:(NSDictionary *)change context:(void *)context
{
	(void)path;
	(void)object;
	(void)change;
	(void)context;
}
@end

@interface CustomStatusView : NSView
@property unsigned clicks, rightPresses, enters, exits, scrolls;
@property CGFloat lastDelta;
@property BOOL inputWasCurrent, trackRelease, releaseInside;
@property BOOL currentEventMatches;
@property NSPoint pressedAt;
@property BOOL ownedTray, windowlessTray, alternate, failUpdate, failDraw;
@end

@implementation CustomStatusView
- (void)rightMouseDown:(NSEvent *)e
{
	++self.rightPresses;
	self.inputWasCurrent = NSApp.currentEvent == e;
	self.pressedAt = [self convertPoint:e.locationInWindow fromView:nil];
}

- (void)mouseEntered:(NSEvent *)e
{
	++self.enters;
	self.inputWasCurrent = NSApp.currentEvent == e;
}

- (void)mouseExited:(NSEvent *)e
{
	++self.exits;
	self.inputWasCurrent = NSApp.currentEvent == e;
}

- (void)scrollWheel:(NSEvent *)e
{
	++self.scrolls;
	self.lastDelta = e.scrollingDeltaY;
	self.inputWasCurrent = NSApp.currentEvent == e;
}

- (BOOL)mak4OwnTrayView { return self.ownedTray; }
- (BOOL)mak4WindowlessTrayView { return self.windowlessTray; }
- (BOOL)wantsUpdateLayer { return self.windowlessTray; }

- (void)updateLayer
{
	if (self.failUpdate)
		[NSException raise:@"FixtureRenderFailure"
		    format:@"updateLayer"];
	if (self.windowlessTray)
		self.layer.backgroundColor = (self.alternate ?
		    NSColor.blueColor : NSColor.redColor).CGColor;
}

- (void)drawRect:(NSRect)dirty
{
	(void)dirty;
	if (!self.windowlessTray && !self.ownedTray && self.alternate) {
		[NSColor.blueColor setFill];
		NSRectFill(self.bounds);
	}
}

- (void)displayRectIgnoringOpacity:(NSRect)r inContext:(NSGraphicsContext *)c
{
	if (self.failDraw)
		[NSException raise:@"FixtureRenderFailure"
		    format:@"displayRect"];
	[super displayRectIgnoringOpacity:r inContext:c];
}

- (BOOL)acceptsFirstMouse:(NSEvent *)e
{
	(void)e;
	return YES;
}

- (void)mouseDown:(NSEvent *)e
{
	NSEvent *up;
	NSPoint pt;

	++self.clicks;
	self.pressedAt = [self convertPoint:e.locationInWindow fromView:nil];
	if (!self.trackRelease)
		return;
	self.currentEventMatches = NSEqualPoints(
	    NSApp.currentEvent.locationInWindow, e.locationInWindow);
	up = [NSApp nextEventMatchingMask:NSEventMaskLeftMouseUp
	    untilDate:[NSDate dateWithTimeIntervalSinceNow:1]
	    inMode:NSEventTrackingRunLoopMode dequeue:YES];
	pt = [self convertPoint:up.locationInWindow fromView:nil];
	/*
	 * Native retarget includes maxY and excludes minY (AppKit's top edge
	 * convention).
	 */
	self.releaseInside = up && pt.x >= NSMinX(self.bounds) &&
	    pt.x < NSMaxX(self.bounds) && pt.y > NSMinY(self.bounds) &&
	    pt.y <= NSMaxY(self.bounds);
}
@end

static void
pumpUntil(BOOL (^done)(void))
{
	require(test_pump_app_until(done, 5.0),
	    "timed out waiting for run loop work");
}

static void
settle(void)
{
	test_pump_app_for(0.25);
}

static unsigned long
counter(const char *name)
{
	const char *reply = invoke("verify", "");
	char key[64];
	const char *p;

	snprintf(key, sizeof(key), "%s=", name);
	p = strstr(reply, key);
	require(p != NULL, "missing counters");
	return strtoul(p + strlen(key), NULL, 10);
}

static IOSurfaceRef
recvFrame(mach_port_t receiver, pid_t *owner, uint64_t *identity,
    const char *ctx, uint64_t matchId, size_t width)
{
	__block IOSurfaceRef got = NULL;

	@try {
		pumpUntil(^BOOL {
			IOSurfaceRef next = NULL;

			while (mak4_status_receive_pixels(receiver, 0, owner,
			    identity, &next, NULL) == KERN_SUCCESS) {
				if (!width || ((!matchId ||
				    *identity == matchId) &&
				    IOSurfaceGetWidth(next) == width)) {
					if (got)
						CFRelease(got);
					got = next;
					if (!width)
						break;
				} else {
					CFRelease(next);
				}
			}
			return got != NULL;
		});
	} @catch (NSException *ex) {
		if (ctx)
			fprintf(stderr, "%s: %s", ctx, invoke("verify", ""));
		@throw;
	}
	return got;
}

static NSString *
slotPayload(uint64_t wid, NSRect frame, BOOL visible, CGFloat scale, id cell,
    BOOL drawn)
{
	NSMutableDictionary *d = [@{
		@"window": @(wid),
		@"frame": NSStringFromRect(frame),
		@"visible": @(visible),
		@"scale": @(scale)
	} mutableCopy];

	if (cell)
		d[@"cell"] = cell;
	if (drawn)
		d[@"drawn"] = @YES;
	return mak4_remote_encode(@[d]);
}

struct StatusFixture {
	mach_port_t receiver;
	void *library;
	NSString *directory;
	int closeLib;
};

static void
setupFixture(struct StatusFixture *fix, int withRecv, int closeOnExit)
{
	fix->receiver = MACH_PORT_NULL;
	fix->library = NULL;
	fix->directory = nil;
	fix->closeLib = closeOnExit;
	if (withRecv)
		require(mak4_status_pixels_listen(
		    [mak4_remote_channel("org.mak4.panel.status-pixels")
		    UTF8String], &fix->receiver) == KERN_SUCCESS,
		    "fixture receiver registration failed");
	fix->library = dlopen(runtimePath, RTLD_NOW | RTLD_LOCAL);
	require(fix->library != NULL, "status runtime load failed");
	fix->directory = test_mkdtemp_ns();
	test_write_bar_json(fix->directory, @{
		@"location": @"top",
		@"thickness": @48,
		@"integrated": @YES,
		@"customViews": @YES
	});
}

static void
cleanupFixture(struct StatusFixture *fix)
{
	invoke("restore", "");
	if (fix->receiver != MACH_PORT_NULL) {
		mak4_status_pixels_close(fix->receiver);
		fix->receiver = MACH_PORT_NULL;
	}
	if (fix->closeLib && fix->library) {
		dlclose(fix->library);
		fix->library = NULL;
	}
	if (fix->directory) {
		[NSFileManager.defaultManager removeItemAtPath:fix->directory
		    error:nil];
		fix->directory = nil;
	}
}

static NSEvent *
padMouse(NSEventType type, NSWindow *w, NSPoint pt, NSTimeInterval ts,
    NSInteger evNum, float p)
{
	return [NSEvent mouseEventWithType:type location:pt modifierFlags:0
	    timestamp:ts windowNumber:w.windowNumber context:nil
	    eventNumber:evNum clickCount:1 pressure:p];
}

int
main(int argc, char **argv)
{
	@autoreleasepool {
		setvbuf(stdout, NULL, _IONBF, 0);
		/*
		 * Unique channel names keep a running panel host from adopting
		 * this process's items.
		 */
		setenv("MAK4_PANEL_CHANNEL",
		    [NSString stringWithFormat:@"test-%d", getpid()].UTF8String,
		    1);
		if (argc != 3) {
			fputs("usage: menubar-status-test STATUS.dylib MODE\n",
			    stderr);
			return 2;
		}
		runtimePath = argv[1];
		test_app_init(0);

		@try {
			if (!strcmp(argv[2], "--hidden-item-only")) {
				struct StatusFixture fix;
				NSStatusItem *item;
				CustomStatusView *view;
				NSWindow *window;

				setupFixture(&fix, 1, 0);
				item = [NSStatusBar.systemStatusBar
				    statusItemWithLength:22];
				item.autosaveName = [NSString stringWithFormat:
				    @"mak4-hidden-test-%d", getpid()];
				view = [[CustomStatusView alloc]
				    initWithFrame:NSMakeRect(0, 0, 22, 22)];
				view.ownedTray = YES;
				view.windowlessTray = YES;
				test_status_set_view(item, view);
				window = object_getIvar(item,
				    class_getInstanceVariable(
				    NSStatusItem.class, "_fWindow"));
				item.visible = NO;
				settle();
				[window orderOut:nil];
				window.contentView = nil;
				require(window && !window.visible,
				    "hidden fixture still visible");
				@try {
					require(strncmp(invoke("set",
					    fix.directory.UTF8String),
					    "ERROR", 5),
					    "hidden status set failed");
					require(itemState(item) &&
					    window.windowNumber == -1,
					    "hidden item kept native backing");
					require(!item.visible,
					    "retirement changed item "
					    "visibility");
					item.visible = YES;
					settle();
					require(window.windowNumber == -1 &&
					    !itemRegistered(item),
					    "show recreated native "
					    "registration");
					item.visible = NO;
					require(strncmp(invoke("restore", ""),
					    "ERROR", 5),
					    "hidden restoration failed");
					require(test_status_get_view(item) ==
					    view && object_getIvar(item,
					    class_getInstanceVariable(
					    NSStatusItem.class, "_fWindow")) &&
					    !item.visible,
					    "hidden restoration changed view "
					    "or visibility");
				} @finally {
					cleanupFixture(&fix);
					item.visible = YES;
					[NSStatusBar.systemStatusBar
					    removeStatusItem:item];
				}
				puts("PASS: preexisting hidden item retires "
				    "backing, rejects recreation and restores "
				    "view and visibility");
				return 0;
			}

			if (!strcmp(argv[2], "--windowless-tray-only")) {
				struct StatusFixture fix;
				NSStatusItem *item, *plain = nil;
				CustomStatusView *view;
				NSWindow *native;
				NSView *parent;
				NSRect saved;
				NSLayoutConstraint *fixed;
				NSSet *before;
				KVOSink *sink = nil;

				setupFixture(&fix, 1, 0);
				item = [NSStatusBar.systemStatusBar
				    statusItemWithLength:
				    NSVariableStatusItemLength];
				item.visible = YES;
				view = [[CustomStatusView alloc]
				    initWithFrame:NSMakeRect(0, 0, 22, 22)];
				view.ownedTray = YES;
				view.windowlessTray = YES;
				test_status_set_view(item, view);
				native = view.window;
				parent = view.superview;
				saved = view.frame;
				require(native && parent,
				    "fixture native item missing");
				fixed = [view.heightAnchor
				    constraintEqualToConstant:22];
				fixed.active = YES;
				before = [NSSet setWithArray:NSApp.windows];
				@try {
					uint64_t ownedIdentity, customIdentity;
					uint64_t plainIdentity;
					NSString *layout, *customPress;
					NSString *accessibleIdentity;
					NSString *down, *up, *rightDown;
					NSString *rightUp;
					IOSurfaceRef surface = NULL, frame;
					__block pid_t owner = 0;
					__block uint64_t identity = 0;
					const unsigned char *bytes, *painted;
					unsigned failed, failures, idleRenders;
					unsigned cellRenders, clicked, acted;
					unsigned accessibleActions;
					unsigned panelRenders;
					size_t centre, top, frameWidth;
					size_t first, last, y, x;
					int blue;
					CGFloat customWidth, customCell;
					CGFloat customScale, plainWidth, scale;
					CGFloat wider, plainCell;
					__block CGFloat expectedPlainWidth;
					NSString *(^cellSlot)(id);
					NSString *(^plainSlot)(CGFloat);
					IOSurfaceRef (^plainFrame)(void);
					unsigned long (^ink)(IOSurfaceRef,
					    size_t *);
					NSEvent *previousEvent;
					static const unsigned types[] = {
						3u, 8u, 9u, 22u
					};
					size_t it;
					StatusAction *target;
					NSButton *button;
					NSView *wrapper, *wrapperParent;
					NSWindow *plainNative;
					Class buttonClass;
					NSSet *plainBefore;
					NSDictionary *plainState;
					unsigned long plainInk;
					const char *axReply;
					const unsigned char *cellPixels;
					__block NSString *trayMessage = nil;
					id trayObserver;

					require(strncmp(invoke("set",
					    fix.directory.UTF8String),
					    "ERROR", 5),
					    "windowless status set failed");
					ownedIdentity = [itemState(item)[
					    @"identity"]
					    unsignedLongLongValue];
					require(ownedIdentity > UINT32_MAX,
					    "owned identity depends on a "
					    "native model window");
					layout = [NSString stringWithFormat:
					    @"%d 1000 800 48 1", getpid()];
					invoke("remote-status-layout",
					    layout.UTF8String);
					/*
					 * A hidden panel acknowledges the item
					 * without a slot; it must still
					 * publish.
					 */
					invoke("remote-layout",
					    slotPayload(ownedIdentity,
					    NSZeroRect, NO,
					    native.backingScaleFactor, nil,
					    NO).UTF8String);
					@try {
						surface = recvFrame(
						    fix.receiver, &owner,
						    &identity, NULL, 0, 0);
					} @catch (NSException *ex) {
						fprintf(stderr,
						    "first frame: view=%s "
						    "frame=%s window=%p\n%s",
						    object_getClassName(view),
						    NSStringFromRect(
						    view.frame).UTF8String,
						    (__bridge void *)view.window,
						    invoke("verify", ""));
						@throw;
					}
					require(surface && owner == getpid() &&
					    identity == ownedIdentity,
					    "owner surface missing or identity "
					    "changed");
					require(!view.window && !view.superview,
					    "converted view still has a window "
					    "or parent");
					/*
					 * The converted item leaves
					 * WindowServer's system status bar,
					 * also when shown again.
					 */
					require(!itemRegistered(item) &&
					    !object_getIvar(item,
					    class_getInstanceVariable(
					    NSStatusItem.class, "_fWindow")),
					    "converted item kept its native "
					    "model window");
					item.visible = NO;
					settle();
					item.visible = YES;
					settle();
					require(!itemRegistered(item),
					    "showing a converted item "
					    "registered it again");
					/*
					 * Owners draw item backgrounds through
					 * lockFocus (Control Center on
					 * menu-bar visibility changes).
					 */
					@try {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
						[view lockFocus];
						[view unlockFocus];
#pragma clang diagnostic pop
					} @catch (NSException *ex) {
						require(0,
						    "converted view lockFocus "
						    "threw");
					}
					require(!fixed.active &&
					    view.
					    translatesAutoresizingMaskIntoConstraints,
					    "native constraints still control "
					    "converted view");
					require(NSWidth(view.frame) == 30 &&
					    NSHeight(view.frame) == 48,
					    "windowless KDE cell geometry "
					    "differs");
					require(IOSurfaceGetWidth(surface) ==
					    (size_t)ceil(30 *
					    native.backingScaleFactor),
					    "surface scale differs from owner");
					CFRelease(surface);
					invoke("remote-layout",
					    slotPayload(ownedIdentity,
					    NSMakeRect(970, 800, 30, 48), YES,
					    native.backingScaleFactor, nil,
					    NO).UTF8String);
					[view setNeedsDisplay:YES];
					settle();
					require(mak4_status_receive_pixels(
					    fix.receiver, 0, &owner, &identity,
					    &surface, NULL) ==
					    MACH_RCV_TIMED_OUT,
					    "unchanged pixels were "
					    "republished");
					view.alternate = YES;
					[view setNeedsDisplay:YES];
					surface = recvFrame(fix.receiver,
					    &owner, &identity, "changed frame",
					    0, 0);
					require(surface != NULL,
					    "changed view did not publish");
					require(IOSurfaceLock(surface,
					    kIOSurfaceLockReadOnly, NULL) ==
					    kIOReturnSuccess,
					    "changed surface lock failed");
					bytes = (const unsigned char *)
					    IOSurfaceGetBaseAddress(surface);
					require(bytes[0] == 255 &&
					    bytes[2] == 0 && bytes[3] == 255,
					    "changed surface does not contain "
					    "blue pixels");
					IOSurfaceUnlock(surface,
					    kIOSurfaceLockReadOnly, NULL);
					CFRelease(surface);
					failed = (unsigned)counter(
					    "pixelFailures");
					view.failUpdate = YES;
					view.alternate = NO;
					[view setNeedsDisplay:YES];
					settle();
					require(counter("pixelFailures") >
					    failed,
					    "throwing updateLayer did not "
					    "reach the failure path");
					view.failUpdate = NO;
					[view setNeedsDisplay:YES];
					surface = recvFrame(fix.receiver,
					    &owner, &identity, NULL, 0, 0);
					require(surface != NULL,
					    "content change after render "
					    "failure did not recover");
					CFRelease(surface);
					view.alternate = YES;
					[view setNeedsDisplay:YES];
					CFRelease(recvFrame(fix.receiver,
					    &owner, &identity, NULL, 0, 0));
					test_mach_set_qlimit(fix.receiver, 1);
					view.alternate = NO;
					[view setNeedsDisplay:YES];
					settle();
					failures = (unsigned)counter(
					    "pixelFailures");
					view.alternate = YES;
					[view setNeedsDisplay:YES];
					pumpUntil(^BOOL {
						return counter(
						    "pixelFailures") > failures;
					});
					require(mak4_status_receive_pixels(
					    fix.receiver, 0, &owner, &identity,
					    &surface, NULL) == KERN_SUCCESS,
					    "queued frame missing during "
					    "pressure test");
					CFRelease(surface);
					surface = recvFrame(fix.receiver,
					    &owner, &identity, NULL, 0, 0);
					require(surface != NULL,
					    "queue-pressure retry did not "
					    "publish the latest frame");
					CFRelease(surface);
					idleRenders = (unsigned)counter(
					    "pixelRenders");
					settle();
					require(counter("pixelRenders") ==
					    idleRenders,
					    "idle windowless owner keeps "
					    "rendering");
					require([[NSSet setWithArray:
					    NSApp.windows]
					    isSubsetOfSet:before],
					    "conversion created an AppKit "
					    "source window");
					require(strstr(invoke("verify", ""),
					    "sourceContexts=0") != NULL,
					    "conversion published a source "
					    "layer context");
					invoke("restore", "");
					require(view.window == native &&
					    native.windowNumber > 0 &&
					    fixed.active &&
					    NSEqualRects(view.frame, saved),
					    "windowless owner restoration "
					    "differs");
					native = view.window;
					parent = view.superview;
					require(itemRegistered(item),
					    "restored item is not registered "
					    "with WindowServer again");

					/*
					 * A third-party custom view, declaring
					 * nothing, converts with customViews.
					 */
					view.ownedTray = NO;
					view.windowlessTray = NO;
					view.alternate = NO;
					view.layer.backgroundColor = nil;
					sink = [KVOSink new];
					[view addObserver:sink
					    forKeyPath:@"alternate" options:0
					    context:NULL];
					require(strncmp(invoke("set",
					    fix.directory.UTF8String),
					    "ERROR", 5),
					    "custom status set failed");
					customIdentity = [itemState(item)[
					    @"identity"]
					    unsignedLongLongValue];
					require(customIdentity > UINT32_MAX,
					    "custom identity depends on a "
					    "native model window");
					invoke("remote-status-layout",
					    layout.UTF8String);
					invoke("remote-layout",
					    slotPayload(customIdentity,
					    NSMakeRect(970, 800, 30, 48), YES,
					    native.backingScaleFactor, nil,
					    NO).UTF8String);
					surface = recvFrame(fix.receiver,
					    &owner, &identity, "custom frame",
					    0, 0);
					require(counter("raster") == 1 &&
					    !view.window && !view.superview,
					    "third-party custom view did not "
					    "convert");
					require(NSHeight(view.bounds) ==
					    NSHeight(saved),
					    "generic tray content was "
					    "stretched instead of centred");
					CFRelease(surface);

					/*
					 * A drawRect: view under KVO repaints
					 * into a new frame when its state
					 * changes.
					 */
					view.alternate = YES;
					[view setNeedsDisplay:YES];
					surface = recvFrame(fix.receiver,
					    &owner, &identity,
					    "custom repaint", 0, 0);
					require(IOSurfaceLock(surface,
					    kIOSurfaceLockReadOnly, NULL) ==
					    kIOReturnSuccess,
					    "custom repaint lock failed");
					painted = (const unsigned char *)
					    IOSurfaceGetBaseAddress(surface);
					centre = (IOSurfaceGetHeight(surface) /
					    2) *
					    IOSurfaceGetBytesPerRow(surface);
					blue = painted[centre] == 255 &&
					    painted[centre + 2] == 0 &&
					    painted[centre + 3] == 255;
					IOSurfaceUnlock(surface,
					    kIOSurfaceLockReadOnly, NULL);
					CFRelease(surface);
					require(blue,
					    "custom drawRect: repaint did not "
					    "reach the panel");
					failed = (unsigned)counter(
					    "pixelFailures");
					view.failDraw = YES;
					view.alternate = NO;
					[view setNeedsDisplay:YES];
					settle();
					require(counter("pixelFailures") >
					    failed,
					    "throwing render did not reach the "
					    "failure path");
					view.failDraw = NO;
					[view setNeedsDisplay:YES];
					surface = recvFrame(fix.receiver,
					    &owner, &identity, NULL, 0, 0);
					require(surface != NULL,
					    "content change after drawing "
					    "exception did not recover");
					CFRelease(surface);
					view.alternate = NO;

					/*
					 * The host's tray cell: the view keeps
					 * its width, centred where it is
					 * drawn, so input still lands on it.
					 */
					customWidth = NSWidth(view.frame);
					customCell = customWidth + 10;
					customScale = native.backingScaleFactor;
					cellSlot = ^NSString *(id cell) {
						return slotPayload(
						    customIdentity,
						    NSMakeRect(970, 800,
						    customCell, 48), YES,
						    customScale, cell, NO);
					};
					invoke("remote-layout",
					    cellSlot(NSStringFromSize(
					    NSMakeSize(customCell, 48)))
					    .UTF8String);
					surface = recvFrame(fix.receiver,
					    &owner, &identity, "custom cell",
					    0, (size_t)ceil(customCell *
					    customScale));
					CFRelease(surface);
					require(NSWidth(view.frame) ==
					    customWidth,
					    "a host cell resized a custom "
					    "view");
					/*
					 * Malformed cells, or none from an
					 * older host, leave the last cell.
					 */
					cellRenders = (unsigned)counter(
					    "pixelRenders");
					invoke("remote-layout",
					    cellSlot(@"{-4, 48}").UTF8String);
					invoke("remote-layout",
					    cellSlot(@7).UTF8String);
					invoke("remote-layout",
					    cellSlot(nil).UTF8String);
					settle();
					require(counter("pixelRenders") ==
					    cellRenders,
					    "a malformed cell changed the "
					    "item");
					clicked = view.clicks;
					customPress = [NSString
					    stringWithFormat:@"%llu 1 10 24 0 0",
					    customIdentity];
					require(!strncmp(invoke("remote-input",
					    customPress.UTF8String), "PASS:",
					    5), "custom remote-input failed");
					require(view.clicks == clicked + 1,
					    "forwarded press did not reach the "
					    "custom view");
					require(view.pressedAt.x == 10 -
					    round(5 * customScale) /
					    customScale &&
					    view.pressedAt.y ==
					    NSMidY(view.bounds),
					    "a press in the cell missed where "
					    "the custom view is drawn");
					previousEvent = NSApp.currentEvent;
					for (it = 0; it < sizeof(types) /
					    sizeof(types[0]); ++it) {
						NSString *input = [NSString
						    stringWithFormat:
						    @"%llu %u 10 24 1.25 -2.5",
						    customIdentity, types[it]];

						require(!strncmp(invoke(
						    "remote-input",
						    input.UTF8String),
						    "PASS:", 5),
						    "custom event delivery "
						    "failed");
						require(view.inputWasCurrent,
						    "custom event did not "
						    "become currentEvent");
						require(NSApp.currentEvent ==
						    previousEvent,
						    "custom event replaced the "
						    "prior currentEvent");
					}
					require(view.rightPresses == 1 &&
					    view.enters == 1 &&
					    view.exits == 1 &&
					    view.scrolls == 1,
					    "custom event type was not routed "
					    "exactly once");
					require(fabs(view.lastDelta + 2.5) <
					    0.001,
					    "custom scroll delta changed");
					require(view.pressedAt.x == 10 -
					    round(5 * customScale) /
					    customScale &&
					    view.pressedAt.y ==
					    NSMidY(view.bounds),
					    "right press lost cell "
					    "coordinates");
					[view removeObserver:sink
					    forKeyPath:@"alternate"];
					sink = nil;
					[NSNotificationCenter.defaultCenter
					    postNotificationName:
					    NSWindowWillCloseNotification
					    object:native];
					require(!native.visible &&
					    !view.window &&
					    native.windowNumber == -1,
					    "raster close recreated its "
					    "retired source");
					[native orderFrontRegardless];
					settle();
					require(!view.window &&
					    native.windowNumber == -1,
					    "retained raster recreated native "
					    "backing");
					invoke("restore", "");
					require(view.window == native &&
					    view.superview == parent &&
					    fixed.active,
					    "custom view restoration differs");

					/*
					 * A plain button is drawn by the panel
					 * too: no window, its width from the
					 * item's length, centred in the cell,
					 * the press judged as its cell would,
					 * exact restoration.
					 */
					plain = [NSStatusBar.systemStatusBar
					    statusItemWithLength:
					    NSVariableStatusItemLength];
					plain.visible = YES;
					plain.button.title = @"Plain";
					target = [StatusAction new];
					plain.button.target = target;
					plain.button.action = @selector(invoke:);
					settle();
					button = plain.button;
					wrapper = button.superview;
					wrapperParent = wrapper.superview;
					plainNative = button.window;
					buttonClass = object_getClass(button);
					require(plainNative && wrapperParent &&
					    wrapper.subviews.count == 1,
					    "fixture plain item missing");
					plainWidth = NSWidth(wrapper.frame);
					scale = plainNative.backingScaleFactor;
					plainBefore = [NSSet setWithArray:
					    NSApp.windows];
					require(strncmp(invoke("set",
					    fix.directory.UTF8String),
					    "ERROR", 5),
					    "plain button set failed");
					plainState = itemState(plain);
					require(plainState != nil,
					    "lifecycle state entry "
					    "unavailable");
					plainIdentity = [plainState[
					    @"identity"]
					    unsignedLongLongValue];
					require(plainIdentity > UINT32_MAX,
					    "plain item identity depends on "
					    "its native window");
					wrapper = plainState[@"root"];
					invoke("remote-status-layout",
					    layout.UTF8String);
					expectedPlainWidth = plainWidth;
					plainSlot = ^NSString *(CGFloat width) {
						expectedPlainWidth = width;
						return slotPayload(
						    plainIdentity,
						    NSMakeRect(900, 800,
						    width, 48), YES, scale,
						    NSStringFromSize(NSMakeSize(
						    width, 48)), NO);
					};
					invoke("remote-layout",
					    plainSlot(plainWidth).UTF8String);
					/* Frames of this item only, newest last. */
					plainFrame = ^IOSurfaceRef {
						return recvFrame(fix.receiver,
						    &owner, &identity,
						    "plain frame",
						    plainIdentity,
						    (size_t)ceil(
						    expectedPlainWidth *
						    scale));
					};
					ink = ^unsigned long(IOSurfaceRef f,
					    size_t *topPtr) {
						const unsigned char *p;
						size_t row, fy, fx;
						unsigned long sum = 0;

						IOSurfaceLock(f,
						    kIOSurfaceLockReadOnly,
						    NULL);
						p = (const unsigned char *)
						    IOSurfaceGetBaseAddress(f);
						row = IOSurfaceGetBytesPerRow(f);
						*topPtr = SIZE_MAX;
						for (fy = 0;
						    fy < IOSurfaceGetHeight(f);
						    fy++)
							for (fx = 0;
							    fx <
							    IOSurfaceGetWidth(f);
							    fx++)
								if (p[fy * row +
								    fx * 4 +
								    3]) {
									sum += p[fy * row + fx * 4] +
									    p[fy * row + fx * 4 + 1] +
									    p[fy * row + fx * 4 + 2];
									if (*topPtr ==
									    SIZE_MAX)
										*topPtr = fy;
								}
						IOSurfaceUnlock(f,
						    kIOSurfaceLockReadOnly,
						    NULL);
						return sum;
					};
					frame = plainFrame();
					require(!wrapper.superview &&
					    !button.window &&
					    [[NSSet setWithArray:NSApp.windows]
					    isSubsetOfSet:plainBefore],
					    "plain button kept a parent or "
					    "made a window");
					require(IOSurfaceGetWidth(frame) ==
					    (size_t)ceil(plainWidth * scale) &&
					    IOSurfaceGetHeight(frame) ==
					    (size_t)ceil(48 * scale),
					    "plain button cell size differs");
					top = 0;
					plainInk = ink(frame, &top);
					require(plainInk > 0 &&
					    top >= (size_t)(12 * scale),
					    "plain button is not drawn centred "
					    "in its cell");
					CFRelease(frame);
					require(!itemRegistered(plain),
					    "a windowless plain button is "
					    "still registered with "
					    "WindowServer");
					accessibleIdentity =
					    @(plainIdentity).stringValue;
					accessibleActions = actions;
					button.enabled = NO;
					require(!strncmp(invoke("remote-ax",
					    accessibleIdentity.UTF8String),
					    "ERROR:", 6) &&
					    actions == accessibleActions,
					    "disabled accessibility action "
					    "ran");
					button.enabled = YES;
					axReply = invoke("remote-ax",
					    accessibleIdentity.UTF8String);
					if (strncmp(axReply, "PASS:", 5))
						fprintf(stderr,
						    "accessibility reply: %s",
						    axReply);
					require(!strncmp(axReply, "PASS:", 5),
					    "accessibility press was refused "
					    "after enabling");
					pumpUntil(^BOOL {
						return actions ==
						    accessibleActions + 1;
					});
					require(!strncmp(invoke("remote-ax",
					    "0 invalid"), "ERROR:", 6) &&
					    actions == accessibleActions + 1,
					    "malformed accessibility identity "
					    "acted");
					plain.visible = NO;
					settle();
					require(!strncmp(invoke("remote-ax",
					    accessibleIdentity.UTF8String),
					    "ERROR:", 6),
					    "hidden item accepted "
					    "accessibility action");
					plain.visible = YES;
					settle();
					require(!strncmp(invoke("remote-ax",
					    accessibleIdentity.UTF8String),
					    "PASS:", 5),
					    "accessibility press was refused "
					    "after showing");
					pumpUntil(^BOOL {
						return actions ==
						    accessibleActions + 2;
					});

					/*
					 * A press lights the cell
					 * (Icon.active) and the release sends
					 * the action once.
					 */
					acted = actions;
					down = [NSString stringWithFormat:
					    @"%ld 1 10 24 1 0",
					    (long)plainIdentity];
					up = [NSString stringWithFormat:
					    @"%ld 2 10 24 1.1 0",
					    (long)plainIdentity];
					plain.visible = NO;
					settle();
					require(!strncmp(invoke("remote-input",
					    down.UTF8String), "ERROR:", 6) &&
					    !strncmp(invoke("remote-input",
					    up.UTF8String), "ERROR:", 6),
					    "hidden item accepted queued "
					    "pointer input");
					require(actions == acted,
					    "hidden pointer input activated an "
					    "item");
					plain.visible = YES;
					settle();
					invoke("remote-layout",
					    slotPayload(plainIdentity,
					    NSZeroRect, NO, scale, nil,
					    NO).UTF8String);
					require(!strncmp(invoke("remote-input",
					    down.UTF8String), "ERROR:", 6) &&
					    !strncmp(invoke("remote-input",
					    up.UTF8String), "ERROR:", 6),
					    "withdrawn slot accepted queued "
					    "pointer input");
					require(actions == acted,
					    "withdrawn slot activated an item");
					invoke("remote-layout",
					    plainSlot(NSWidth(wrapper.frame))
					    .UTF8String);
					require(!strncmp(invoke("remote-input",
					    down.UTF8String), "PASS:", 5),
					    "withdrawal fixture press failed");
					invoke("remote-layout",
					    slotPayload(plainIdentity,
					    NSZeroRect, NO, scale, nil,
					    NO).UTF8String);
					invoke("remote-layout",
					    plainSlot(NSWidth(wrapper.frame))
					    .UTF8String);
					require(!strncmp(invoke("remote-input",
					    up.UTF8String), "PASS:", 5),
					    "reshown slot release failed");
					require(actions == acted,
					    "withdrawn press survived slot "
					    "recreation");
					require(!strncmp(invoke("remote-input",
					    down.UTF8String), "PASS:", 5),
					    "plain button press failed");
					require(actions == acted,
					    "plain button acted on the press "
					    "with a release mask");
					frame = plainFrame();
					require(ink(frame, &top) > plainInk,
					    "a held plain button is not drawn "
					    "with Icon.active");
					CFRelease(frame);
					require(!strncmp(invoke("remote-input",
					    up.UTF8String), "PASS:", 5),
					    "plain button release failed");
					require(actions == acted + 1,
					    "plain button release did not send "
					    "its action once");
					frame = plainFrame();
					require(ink(frame, &top) == plainInk,
					    "Icon.active stayed on after "
					    "release");
					CFRelease(frame);

					/*
					 * A right press acts only when the
					 * button's mask names it.
					 */
					rightDown = [NSString stringWithFormat:
					    @"%ld 3 10 24 2 0",
					    (long)plainIdentity];
					rightUp = [NSString stringWithFormat:
					    @"%ld 4 10 24 2.1 0",
					    (long)plainIdentity];
					invoke("remote-input",
					    rightDown.UTF8String);
					invoke("remote-input",
					    rightUp.UTF8String);
					require(actions == acted + 1,
					    "a right press acted without a "
					    "right-mouse mask");
					[button sendActionOn:
					    NSEventMaskLeftMouseUp |
					    NSEventMaskRightMouseUp];
					invoke("remote-input",
					    rightDown.UTF8String);
					invoke("remote-input",
					    rightUp.UTF8String);
					require(actions == acted + 2,
					    "a right release did not act with "
					    "a right-mouse mask");
					while (mak4_status_receive_pixels(
					    fix.receiver, 0, &owner, &identity,
					    &frame, NULL) == KERN_SUCCESS)
						CFRelease(frame);

					/*
					 * A longer title widens the item
					 * without a window.
					 */
					plain.button.title =
					    @"Plain and longer";
					settle();
					wider = NSWidth(wrapper.frame);
					require(wider > plainWidth,
					    "a windowless plain button did not "
					    "follow its title's length");
					invoke("remote-layout",
					    plainSlot(wider).UTF8String);
					frame = plainFrame();
					require(IOSurfaceGetWidth(frame) ==
					    (size_t)ceil(wider * scale),
					    "a wider plain button kept its old "
					    "cell");
					CFRelease(frame);

					/*
					 * A host cell wider than the button:
					 * the button is drawn centred in all
					 * of it.
					 */
					plainCell = ceil(wider) + 16;
					expectedPlainWidth = plainCell;
					invoke("remote-layout",
					    slotPayload(plainIdentity,
					    NSMakeRect(900, 800, plainCell,
					    48), YES, scale,
					    NSStringFromSize(NSMakeSize(
					    plainCell, 48)), NO).UTF8String);
					frame = plainFrame();
					frameWidth = IOSurfaceGetWidth(frame);
					first = SIZE_MAX;
					last = 0;
					IOSurfaceLock(frame,
					    kIOSurfaceLockReadOnly, NULL);
					cellPixels = (const unsigned char *)
					    IOSurfaceGetBaseAddress(frame);
					for (y = 0;
					    y < IOSurfaceGetHeight(frame); y++)
						for (x = 0; x < frameWidth; x++)
							if (cellPixels[y *
							    IOSurfaceGetBytesPerRow(
							    frame) +
							    x * 4 + 3]) {
								if (x < first)
									first = x;
								if (x > last)
									last = x;
							}
					IOSurfaceUnlock(frame,
					    kIOSurfaceLockReadOnly, NULL);
					CFRelease(frame);
					require(frameWidth == (size_t)ceil(
					    plainCell * scale),
					    "a plain button ignored its host "
					    "cell");
					require(first != SIZE_MAX &&
					    first >= (size_t)(7 * scale) &&
					    labs((long)first -
					    (long)(frameWidth - 1 - last)) <=
					    (long)ceil(scale) + 1,
					    "plain button is not centred in "
					    "its host cell");

					/*
					 * A button naming a panel applet
					 * publishes it, and once the host
					 * draws it nothing renders.
					 */
					trayObserver =
					    [NSDistributedNotificationCenter
					    .defaultCenter
					    addObserverForName:
					    mak4_remote_channel(
					    "org.mak4.panel.tray-surfaces")
					    object:nil
					    queue:NSOperationQueue.mainQueue
					    usingBlock:^(NSNotification *note) {
						trayMessage = note.object;
					    }];
					objc_setAssociatedObject(button,
					    sel_registerName("mak4TrayApplet"),
					    @"keyboard",
					    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
					[button setNeedsDisplay:YES];
					pumpUntil(^BOOL {
						return [trayMessage
						    containsString:
						    @"\"applet\":\"keyboard\""];
					});
					[NSDistributedNotificationCenter
					    .defaultCenter
					    removeObserver:trayObserver];
					invoke("remote-layout",
					    slotPayload(plainIdentity,
					    NSMakeRect(900, 800, wider, 48),
					    YES, scale, nil, YES).UTF8String);
					settle();
					panelRenders = (unsigned)counter(
					    "pixelRenders");
					plain.button.title = @"Plain";
					settle();
					require(counter("pixelRenders") ==
					    panelRenders &&
					    strstr(invoke("verify", ""),
					    "=panel") != NULL,
					    "a panel-drawn plain button still "
					    "renders");
					objc_setAssociatedObject(button,
					    sel_registerName("mak4TrayApplet"),
					    nil,
					    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
					invoke("restore", "");
					require(button.window &&
					    button.window != plainNative &&
					    plain.button == button &&
					    object_getClass(button) ==
					    buttonClass,
					    "plain button restoration differs");
					require(!strncmp(invoke("remote-ax",
					    accessibleIdentity.UTF8String),
					    "ERROR:", 6),
					    "retired runtime accepted a stale "
					    "accessibility request");
					require(!wrapper.appearance &&
					    itemRegistered(plain),
					    "restored plain button kept panel "
					    "state");
					require(strncmp(invoke("set",
					    fix.directory.UTF8String),
					    "ERROR", 5),
					    "plain close fixture set failed");
					[NSStatusBar.systemStatusBar
					    removeStatusItem:plain];
					plain = nil;
					invoke("refresh", "");
					require(!strncmp(invoke("remote-ax",
					    accessibleIdentity.UTF8String),
					    "ERROR:", 6),
					    "removed item accepted a stale "
					    "accessibility request");
					invoke("restore", "");
				} @finally {
					if (sink)
						[view removeObserver:sink
						    forKeyPath:@"alternate"];
					if (plain)
						[NSStatusBar.systemStatusBar
						    removeStatusItem:plain];
					cleanupFixture(&fix);
					[NSStatusBar.systemStatusBar
					    removeStatusItem:item];
				}
				puts("PASS: windowless owned, custom and "
				    "plain-button status items publish changed "
				    "IOSurfaces, suppress identical pixels, "
				    "create no source window/context, judge "
				    "presses and restore their native parents "
				    "and constraints");
				return 0;
			}

			if (!strcmp(argv[2], "--tracking-only")) {
				static const CGFloat ys[] = {0.5, 55.5};
				CGFloat outside = 0;
				NSScreen *screen;
				NSPanel *host;
				CustomStatusView *view;
				size_t iy;

				/*
				 * No native bar or foreground activation
				 * needed for the host's tracking contract.
				 */
				for (screen in NSScreen.screens)
					if (NSMaxX(screen.frame) > outside)
						outside = NSMaxX(screen.frame);
				host = mak4_hosted_panel_create(
				    NSMakeRect(outside + 100, 0, 52, 56), NULL);
				require(host != nil,
				    "status panel creation failed");
				host.releasedWhenClosed = NO;
				/*
				 * AppKit tracking needs native backing,
				 * outside every display.
				 */
				[host orderFrontRegardless];
				view = [[CustomStatusView alloc]
				    initWithFrame:NSMakeRect(10, 17, 30, 22)];
				[host.contentView addSubview:view];
				[host setValue:view forKey:@"itemContent"];
				view.trackRelease = YES;
				for (iy = 0; iy < sizeof(ys) / sizeof(ys[0]);
				    iy++) {
					NSPoint point = NSMakePoint(26, ys[iy]);
					NSTimeInterval ts = NSProcessInfo
					    .processInfo.systemUptime;

					[NSApp postEvent:padMouse(
					    NSEventTypeLeftMouseUp, host, point,
					    ts, 1, 0) atStart:NO];
					[host sendEvent:padMouse(
					    NSEventTypeLeftMouseDown, host,
					    point, ts, 0, 1)];
					require(view.currentEventMatches,
					    "currentEvent retained uncorrected "
					    "padding coordinates");
					require(view.releaseInside,
					    "tracking loop received release "
					    "outside native content");
					require(![host valueForKey:
					    @"pressMonitor"],
					    "release left tracking monitor "
					    "installed");
				}
				[host close];
				puts("PASS: currentEvent and tracking-loop "
				    "release corrected at both padding edges");
				return 0;
			}

			if (!strcmp(argv[2], "--scene-only")) {
				Class sceneWindow = objc_getClass(
				    "AppKit.NSHostedViewSceneWindow");
				struct StatusFixture fix;
				NSWindow *(^makeScene)(NSString *, BOOL);
				NSWindow *scenes[6], *late = nil;
				SceneProbeView *lateView = nil;
				size_t i;

				require(sceneWindow != nil,
				    "AppKit.NSHostedViewSceneWindow missing");
				setupFixture(&fix, 0, 1);
				makeScene = ^NSWindow *(NSString *identifier,
				    BOOL show) {
					NSWindow *w = [[sceneWindow alloc]
					    initWithContentRect:NSMakeRect(
					    -2000, -2000, 24, 24)
					    styleMask:NSWindowStyleMaskBorderless
					    backing:NSBackingStoreBuffered
					    defer:NO];
					SceneProbeView *v =
					    [[SceneProbeView alloc]
					    initWithFrame:NSMakeRect(0, 0, 24,
					    24)];

					w.releasedWhenClosed = NO;
					v.sceneIdentifier = identifier;
					[w.contentView addSubview:v];
					if (show)
						[w orderFrontRegardless];
					return w;
				};
				scenes[0] = makeScene(
				    @"com.apple.menuextra.clock", YES);
				scenes[1] = makeScene(
				    @"com.apple.menuextra.clock", NO);
				scenes[2] = makeScene(
				    @"com.apple.menuextra.wifi", YES);
				scenes[3] = makeScene(
				    @"com.apple.menuextra.wifi", NO);
				scenes[4] = makeScene(
				    @"com.apple.menuextra.focus", YES);
				scenes[5] = makeScene(
				    @"com.apple.menuextra.focus", NO);
				late = makeScene(nil, YES);
				lateView = late.contentView.subviews.firstObject;
				@try {
					require(strncmp(invoke("set",
					    fix.directory.UTF8String),
					    "ERROR", 5),
					    "scene status set failed");
					require(counter("retiredClocks") == 1,
					    "scene clock did not report "
					    "retiredClocks=1");
					require(counter("raster") == 0,
					    "built-in scene entered raster "
					    "transport");
					require(!scenes[0].visible &&
					    !scenes[1].visible,
					    "clock scene replicas stayed "
					    "visible");
					require(!scenes[2].visible &&
					    !scenes[3].visible,
					    "wifi scene replicas stayed "
					    "visible");
					require(!scenes[4].visible &&
					    !scenes[5].visible,
					    "unmapped built-in scene replicas "
					    "stayed visible");
					require(late.visible,
					    "unresolved scene retired early");
					lateView.sceneIdentifier =
					    @"com.apple.menuextra.bluetooth";
					pumpUntil(^BOOL {
						return !late.visible;
					});
					[scenes[0] orderFrontRegardless];
					[scenes[0] orderFront:nil];
					[scenes[4] orderFrontRegardless];
					require(!scenes[0].visible &&
					    !scenes[4].visible,
					    "retired scene replica ordered "
					    "back in while active");
					invoke("restore", "");
					require(scenes[0].visible &&
					    scenes[2].visible &&
					    scenes[4].visible &&
					    late.visible,
					    "originally visible scene replicas "
					    "did not restore");
					require(!scenes[1].visible &&
					    !scenes[3].visible &&
					    !scenes[5].visible,
					    "originally hidden scene replicas "
					    "became visible on restore");
				} @finally {
					for (i = 0; i < sizeof(scenes) /
					    sizeof(scenes[0]); i++)
						[scenes[i] close];
					[late close];
					cleanupFixture(&fix);
				}
				puts("PASS: scene replicas and clock retired "
				    "and restored cleanly");
				return 0;
			}
			return 2;
		} @catch (NSException *ex) {
			fprintf(stderr, "%s\n", ex.reason.UTF8String);
			return 1;
		}
	}
}
