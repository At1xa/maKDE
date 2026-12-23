/*
 * Consolidated own-process status runtime test: rehosting, tracking,
 * bottom popups, system banners, accessibility/extended input and order.
 */
#define TEST_APPKIT
#define TEST_MACH
static void require(int ok, const char *msg);
#define REQUIRE(e, m) require(!!(e), (m))
#include "helpers.h"
#import <QuartzCore/QuartzCore.h>
#import <objc/message.h>
#import <objc/runtime.h>
#include <IOSurface/IOSurfaceRef.h>
#include <dlfcn.h>
#include <math.h>
#include <stdint.h>

#include "../src/objc.h"
#include "../src/menubar/remote.h"
#include "../src/menubar/popup-place.h"
#include "../src/menubar/status-order.h"
#include "../src/menubar/status-pixels.h"
#include "../src/menubar/status-render.h"

typedef const char *(*Call)(const char *, const char *);
typedef void (*CcVTimeFn)(int);
typedef int (*CcStepFn)(uint64_t);
typedef Class (*TrayAxClassFn)(void);
typedef void (*TrayAxMetaFn)(id, id);

static const char *runtimePath;
static void *sharedRuntimeLib;
static unsigned actions;
static NSDictionary *orderGroup;
static NSString *localTrayRaw;
static NSArray *localTrayMeta;
static NSArray *localBannerSlots;
static BOOL localBannerSlotsAcked;
static unsigned localDncBannerPosts;
static uint64_t localPopWatchId;
static unsigned localPopOpens, localPopCloses;
static uint64_t orderIdentities[3];
static IMP origDncPostImp;
typedef void (*PubSinkFn)(const char *, const char *);
typedef void (*SetPubSinkFn)(PubSinkFn);
static IMP origNsWinOrderImp, origNsWinFrontImp;
static IMP origPopoverShowImp;

struct PopoverCapture {
	int active, called;
	NSRect rect;
	__unsafe_unretained NSView *view;
	NSRectEdge edge;
	__unsafe_unretained NSWindow *popWin;
};
static struct PopoverCapture popCap;

static BOOL *
mockVisPtr(id self)
{
	Ivar iv = class_getInstanceVariable(object_getClass(self),
	                                    "_mockVisible");

	return iv ? (BOOL *)((char *)(__bridge void *)self +
	                     ivar_getOffset(iv)) :
	            NULL;
}

static BOOL
offscreenIsVisible(id self, SEL _cmd)
{
	BOOL *p = mockVisPtr(self);

	(void)_cmd;
	return p ? *p : NO;
}

static void
offscreenOrderWindow(id self, SEL _cmd, NSInteger place, NSInteger other)
{
	BOOL *p = mockVisPtr(self);

	(void)_cmd;
	(void)other;
	if (p)
		*p = (place != 0);
}

static void
offscreenOrderFront(id self, SEL _cmd, id sender)
{
	(void)_cmd;
	(void)sender;
	((void (*)(id, SEL, NSInteger, NSInteger))objc_msgSend)(
		self, @selector(orderWindow:relativeTo:), NSWindowAbove, 0);
}

static void
offscreenOrderOut(id self, SEL _cmd, id sender)
{
	(void)_cmd;
	(void)sender;
	((void (*)(id, SEL, NSInteger, NSInteger))objc_msgSend)(
		self, @selector(orderWindow:relativeTo:), NSWindowOut, 0);
}

static void
offscreenOrderFrontRegardless(id self, SEL _cmd)
{
	BOOL *p = mockVisPtr(self);

	(void)_cmd;
	if (p)
		*p = YES;
}

static void
offscreenClose(id self, SEL _cmd)
{
	BOOL *p = mockVisPtr(self);

	(void)_cmd;
	if (p)
		*p = NO;
	[NSNotificationCenter.defaultCenter
	    postNotificationName:NSWindowWillCloseNotification
	                  object:self];
}

static void
offscreenDisplayIfNeeded(id self, SEL _cmd)
{
	(void)self;
	(void)_cmd;
}

static void
addOffscreenMethods(Class cls, int withOrderHooks)
{
	size_t al = offsetof(
		struct {
			char c;
			BOOL v;
		},
		v);
	uint8_t align = 0;

	while (((size_t)1 << align) < al)
		align++;
	require(class_addIvar(cls, "_mockVisible", sizeof(BOOL), align, "c"),
	        "add _mockVisible ivar failed");
	require(class_addMethod(cls, @selector(isVisible),
	                        (IMP)offscreenIsVisible, "B16@0:8") &&
	        class_addMethod(cls, @selector(orderFront:),
	                        (IMP)offscreenOrderFront, "v24@0:8@16") &&
	        class_addMethod(cls, @selector(orderOut:),
	                        (IMP)offscreenOrderOut, "v24@0:8@16") &&
	        class_addMethod(cls, @selector(close), (IMP)offscreenClose,
	                        "v16@0:8") &&
	        class_addMethod(cls, @selector(displayIfNeeded),
	                        (IMP)offscreenDisplayIfNeeded, "v16@0:8"),
	        "add offscreen window methods failed");
	if (withOrderHooks)
		require(class_addMethod(cls,
		                        @selector(orderWindow:relativeTo:),
		                        (IMP)offscreenOrderWindow,
		                        "v32@0:8q16q24") &&
		        class_addMethod(cls, @selector(orderFrontRegardless),
		                        (IMP)offscreenOrderFrontRegardless,
		                        "v16@0:8"),
		        "add offscreen order hooks failed");
}

static Class
offscreenPopoverWinClass(void)
{
	static Class cls;

	if (!cls) {
		cls = objc_allocateClassPair(NSPanel.class,
		                             "MKDOffscreenPopoverWin", 0);
		require(cls != Nil, "alloc MKDOffscreenPopoverWin failed");
		addOffscreenMethods(cls, 1);
		objc_registerClassPair(cls);
	}
	return cls;
}

static void
agWinOrderHook(id self, SEL _cmd, NSInteger place, NSInteger other)
{
	Class ag = objc_getClass("MenuBarCore.DisplayItemAppKitWindow");

	if (ag && [self isKindOfClass:ag]) {
		BOOL *p = mockVisPtr(self);

		if (p)
			*p = (place != 0);
		return;
	}
	((void (*)(id, SEL, NSInteger, NSInteger))origNsWinOrderImp)(
		self, _cmd, place, other);
}

static void
agWinFrontHook(id self, SEL _cmd)
{
	Class ag = objc_getClass("MenuBarCore.DisplayItemAppKitWindow");

	if (ag && [self isKindOfClass:ag]) {
		BOOL *p = mockVisPtr(self);

		if (p)
			*p = YES;
		return;
	}
	((void (*)(id, SEL))origNsWinFrontImp)(self, _cmd);
}

static void
installAgWindowHooks(void)
{
	Method mOrd = class_getInstanceMethod(
		NSWindow.class, @selector(orderWindow:relativeTo:));
	Method mFnt = class_getInstanceMethod(
		NSWindow.class, @selector(orderFrontRegardless));

	if (!origNsWinOrderImp && mOrd)
		origNsWinOrderImp =
			method_setImplementation(mOrd, (IMP)agWinOrderHook);
	if (!origNsWinFrontImp && mFnt)
		origNsWinFrontImp =
			method_setImplementation(mFnt, (IMP)agWinFrontHook);
}

static void
removeAgWindowHooks(void)
{
	Method mOrd = class_getInstanceMethod(
		NSWindow.class, @selector(orderWindow:relativeTo:));
	Method mFnt = class_getInstanceMethod(
		NSWindow.class, @selector(orderFrontRegardless));

	if (origNsWinOrderImp && mOrd) {
		method_setImplementation(mOrd, origNsWinOrderImp);
		origNsWinOrderImp = NULL;
	}
	if (origNsWinFrontImp && mFnt) {
		method_setImplementation(mFnt, origNsWinFrontImp);
		origNsWinFrontImp = NULL;
	}
}

static void
offscreenPopoverShow(id self, SEL _cmd, NSRect r, NSView *v, NSRectEdge edge)
{
	NSViewController *pvc;

	if (!popCap.active) {
		((void (*)(id, SEL, NSRect, NSView *,
		           NSRectEdge))origPopoverShowImp)(self, _cmd, r, v,
		                                           edge);
		return;
	}
	popCap.called++;
	popCap.rect = r;
	popCap.view = v;
	popCap.edge = edge;
	pvc = [self contentViewController];
	if (pvc && pvc.view && popCap.popWin) {
		popCap.popWin.contentView = pvc.view;
		[popCap.popWin orderFront:nil];
	}
}

static void
installOffscreenPopoverHook(void)
{
	Method m = class_getInstanceMethod(
		NSPopover.class,
		@selector(showRelativeToRect:ofView:preferredEdge:));

	if (!origPopoverShowImp && m)
		origPopoverShowImp =
			method_setImplementation(m, (IMP)offscreenPopoverShow);
}

static void
removeOffscreenPopoverHook(void)
{
	Method m = class_getInstanceMethod(
		NSPopover.class,
		@selector(showRelativeToRect:ofView:preferredEdge:));

	if (origPopoverShowImp && m) {
		method_setImplementation(m, origPopoverShowImp);
		origPopoverShowImp = NULL;
	}
}

static void
recordPopupDict(id d)
{
	if ([d isKindOfClass:NSDictionary.class] &&
	    [d[@"pid"] intValue] == getpid() &&
	    [d[@"kind"] isEqual:@"tray"] &&
	    [d[@"id"] unsignedLongLongValue] == localPopWatchId) {
		if ([d[@"open"] intValue])
			++localPopOpens;
		else
			++localPopCloses;
	}
}

static void
recordTrayMessage(NSString *raw)
{
	NSData *bytes;

	if (![raw isKindOfClass:NSString.class])
		return;
	localTrayRaw = raw;
	bytes = [raw dataUsingEncoding:NSUTF8StringEncoding];
	orderGroup = bytes ? [NSJSONSerialization JSONObjectWithData:bytes
	                                                     options:0
	                                                       error:nil] :
	                     nil;
	if ([orderGroup isKindOfClass:NSDictionary.class] &&
	    [orderGroup[@"pid"] intValue] == getpid())
		localTrayMeta = orderGroup[@"surfaces"];
}

static void
localPubSink(const char *verb, const char *msg)
{
	NSString *raw;
	NSData *bytes;

	if (!verb || !msg)
		return;
	raw = @(msg);
	if (!strcmp(verb, "tray")) {
		recordTrayMessage(raw);
	} else if (!strcmp(verb, "banner-slots")) {
		bytes = [raw dataUsingEncoding:NSUTF8StringEncoding];
		if (bytes) {
			id o = [NSJSONSerialization JSONObjectWithData:bytes
			                                       options:0
			                                         error:nil];
			if ([o isKindOfClass:NSDictionary.class])
				localBannerSlots = o[@"slots"];
		}
		localBannerSlotsAcked = YES;
	} else if (!strcmp(verb, "popup")) {
		bytes = [raw dataUsingEncoding:NSUTF8StringEncoding];
		if (bytes)
			recordPopupDict([NSJSONSerialization
			    JSONObjectWithData:bytes
			               options:0
			                 error:nil]);
	}
}

static void
bindPubSink(void *lib, PubSinkFn fn)
{
	SetPubSinkFn setFn;

	if (!lib)
		return;
	setFn = (SetPubSinkFn)dlsym(lib, "mkd_status_set_pub_sink_for_test");
	if (setFn)
		setFn(fn);
}

static void
localDncPostHook(id self, SEL _cmd, NSString *name, id obj,
                 NSDictionary *info, BOOL immediate)
{
	const char *envCh = getenv("MKD_PANEL_CHANNEL");
	NSString *sfx;

	if (envCh && *envCh && [name isKindOfClass:NSString.class]) {
		sfx = [NSString stringWithFormat:@".%s", envCh];
		if ([name hasPrefix:@"org.makde.panel.banner-slots"])
			localDncBannerPosts++;
		if ([name hasSuffix:sfx])
			return;
	}
	((void (*)(id, SEL, NSString *, id, NSDictionary *,
	           BOOL))origDncPostImp)(self, _cmd, name, obj, info,
	                                 immediate);
}

static void
installLocalIPC(void)
{
	Method m;

	if (!origDncPostImp) {
		m = class_getInstanceMethod(
			NSDistributedNotificationCenter.class,
			@selector(postNotificationName:object:userInfo:
			          deliverImmediately:));
		if (m)
			origDncPostImp = method_setImplementation(
				m, (IMP)localDncPostHook);
	}
}

static void
removeLocalIPC(void)
{
	Method m;

	if (origDncPostImp) {
		m = class_getInstanceMethod(
			NSDistributedNotificationCenter.class,
			@selector(postNotificationName:object:userInfo:
			          deliverImmediately:));
		if (m)
			method_setImplementation(m, origDncPostImp);
		origDncPostImp = NULL;
	}
}

@interface MKDMockPopupMenu : NSMenu
@property(nonatomic, copy) void (^onTrack)(void);
@end
@implementation MKDMockPopupMenu
- (BOOL)popUpMenuPositioningItem:(NSMenuItem *)item
                      atLocation:(NSPoint)location
                          inView:(NSView *)view
{
	if (view)
		return [super popUpMenuPositioningItem:item
		                            atLocation:location
		                                inView:view];
	if (self.onTrack)
		self.onTrack();
	return YES;
}
@end

static void
require(int ok, const char *msg)
{
	if (!ok)
		@throw [NSException exceptionWithName:@"MenubarStatusTest"
		                               reason:@(msg)
		                             userInfo:nil];
}

static const char *
resolvedRuntime(void)
{
	NSString *sibling;

	if (runtimePath && !access(runtimePath, R_OK))
		return runtimePath;
	sibling = [[@(runtimePath ? runtimePath : "")
	    stringByDeletingLastPathComponent]
	    stringByAppendingPathComponent:@"menubar-status.dylib"];
	return access(sibling.UTF8String, R_OK) == 0 ? sibling.UTF8String :
	                                               runtimePath;
}

static void *
runtimeHandle(void)
{
	const char *path = resolvedRuntime();
	void *lib;

	if (sharedRuntimeLib)
		return sharedRuntimeLib;
	lib = dlopen(path, RTLD_NOW | RTLD_NOLOAD);
	if (!lib && dlopen(path, RTLD_NOW | RTLD_LOCAL))
		lib = dlopen(path, RTLD_NOW | RTLD_NOLOAD);
	return lib;
}

static const char *
invoke(const char *command, const char *argument)
{
	void *lib = runtimeHandle();
	Call entry;
	const char *reply;

	if (!lib)
		return "ERROR: fixture runtime load failed.";
	entry = (Call)dlsym(lib, "mkd_menubar_status_call");
	reply = entry ? entry(command, argument) :
	                "ERROR: fixture entry missing.";
	if (lib != sharedRuntimeLib)
		dlclose(lib);
	return reply;
}

static NSDictionary *
itemState(NSStatusItem *item)
{
	void *lib = runtimeHandle();
	NSDictionary *(*state)(NSStatusItem *);
	NSDictionary *result;

	state = (NSDictionary *(*)(NSStatusItem *))dlsym(
		lib, "mkd_status_lifecycle_state");
	result = state ? state(item) : nil;
	if (lib && lib != sharedRuntimeLib)
		dlclose(lib);
	return result;
}

static int
itemRegistered(NSStatusItem *item)
{
	Class local = objc_getClass("NSLocalStatusItem");
	Class scene = objc_getClass("NSSceneStatusItem");

	if (local && [item isKindOfClass:local]) {
		Ivar cgs = class_getInstanceVariable(local, "_cgsItem");
		id obj = cgs ? object_getIvar(item, cgs) : nil;

		return [[obj valueForKey:@"installed"] boolValue];
	}
	if (scene && [item isKindOfClass:scene]) {
		Ivar idv = class_getInstanceVariable(scene,
		                                     "_sceneIdentifier");
		Ivar hv = class_getInstanceVariable(scene, "_scene");

		return (idv && object_getIvar(item, idv)) ||
		       (hv && object_getIvar(item, hv));
	}
	return 0;
}

/* Deterministic barrier draining CoreAnimation, AppKit events, CFRunLoop
 * sources, and the main GCD queue without wall-clock sleeps. */
static void
drain_all(void)
{
	int pass;

	for (pass = 0; pass < 2; pass++) {
		NSEvent *ev;
		__block int done = 0;

		[CATransaction flush];
		while ((ev = [NSApp nextEventMatchingMask:NSEventMaskAny
		                                untilDate:NSDate.distantPast
		                                   inMode:NSDefaultRunLoopMode
		                                  dequeue:YES]))
			[NSApp sendEvent:ev];
		while (CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0, true) ==
		       kCFRunLoopRunHandledSource)
			;
		dispatch_async(dispatch_get_main_queue(), ^{
			done = 1;
		});
		while (!done)
			CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.001, true);
	}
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

@interface ExpandedInterfaceSink : NSObject
@property (nonatomic) int begins, ends;
@property (nonatomic) BOOL hadWindow, hadScreen;
@end
@implementation ExpandedInterfaceSink
- (void)statusItem:(NSStatusItem *)item
	didBeginExpandedInterfaceSession:(id)session
{
	NSWindow *w = item.button.window;

	(void)session;
	self.begins++;
	self.hadWindow = w != nil && w.windowNumber == -1;
	self.hadScreen = w != nil && w.screen != nil;
}
- (void)statusItemDidEndExpandedInterfaceSession:(NSStatusItem *)item
					animated:(BOOL)animated
{
	(void)item;
	(void)animated;
	self.ends++;
}
@end

@interface CustomResponderSink : NSResponder
@property (nonatomic) int clicks;
@end
@implementation CustomResponderSink
- (void)mouseDown:(NSEvent *)e
{
	(void)e;
	self.clicks++;
}
@end

@interface MockCCSceneSettings : NSObject
@property (nonatomic) BOOL controlCenterItemIsLiveInstance;
@property (nonatomic) BOOL controlCenterItemIsOnCurrentSpace;
@end
@implementation MockCCSceneSettings
@end

@interface MockControlCenterItemSceneDelegateProxy : NSObject
@property (nonatomic) int handledCount;
@property (nonatomic) BOOL shouldHandle;
@property (nonatomic, copy) NSString *lastPayload;
@end
@implementation MockControlCenterItemSceneDelegateProxy
- (NSSet *)scene:(id)scene handleActions:(NSSet *)actions
{
	(void)scene;
	for (id act in actions) {
		id info = [act respondsToSelector:@selector(info)] ?
		                  ((id (*)(id, SEL))objc_msgSend)(
					  act, @selector(info)) :
		                  nil;
		NSData *d = info && [info respondsToSelector:@selector(
								     objectForSetting:)] ?
		                    ((id (*)(id, SEL, unsigned long))objc_msgSend)(
					    info, @selector(objectForSetting:),
					    0UL) :
		                    nil;
		if ([d isKindOfClass:[NSData class]])
			self.lastPayload = [[NSString alloc]
				initWithData:d
				    encoding:NSUTF8StringEncoding];
		self.handledCount++;
		if (self.shouldHandle)
			return [NSSet setWithObject:act];
	}
	return [NSSet set];
}
@end

@interface MockFBSSceneObserverWrap : NSObject {
	id _observer;
}
- (instancetype)initWithObserver:(id)obs;
@end
@implementation MockFBSSceneObserverWrap
- (instancetype)initWithObserver:(id)obs
{
	if ((self = [super init]))
		_observer = obs;
	return self;
}
@end

@interface MockFBSScene : NSObject
@property (nonatomic, strong) MockCCSceneSettings *settings;
@property (nonatomic, strong) NSArray *obs;
- (NSArray *)_observers;
@end
@implementation MockFBSScene
- (NSArray *)_observers { return self.obs; }
@end

@interface MockHostedViewScene : NSObject {
	id underlyingFBSScene;
}
@property (nonatomic, strong) MockFBSScene *fbs;
- (id)_FBSScene;
@end
@implementation MockHostedViewScene
- (id)_FBSScene { return self.fbs; }
@end

@interface MockSceneContentView : NSObject
@property (nonatomic, weak) id mockWin;
@property (nonatomic) int axPresses;
- (id)window;
- (NSAccessibilityRole)accessibilityRole;
- (BOOL)accessibilityPerformPress;
@end
@implementation MockSceneContentView
- (id)window { return self.mockWin; }
- (NSAccessibilityRole)accessibilityRole
{
	return NSAccessibilityMenuBarItemRole;
}
- (BOOL)accessibilityPerformPress
{
	self.axPresses++;
	return YES;
}
@end

@interface MockSceneWindow : NSObject {
	__weak id _hostedViewScene;
}
@property (nonatomic) BOOL visible;
@property (nonatomic) NSInteger windowNumber;
- (void)attachScene:(id)sc;
- (BOOL)isVisible;
@end
@implementation MockSceneWindow
- (void)attachScene:(id)sc { _hostedViewScene = sc; }
- (BOOL)isVisible { return self.visible; }
@end

@interface KVOSink : NSObject
@end
@implementation KVOSink
- (void)observeValueForKeyPath:(NSString *)p
                      ofObject:(id)o
                        change:(NSDictionary *)c
                       context:(void *)ctx
{
	(void)p;
	(void)o;
	(void)c;
	(void)ctx;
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
- (BOOL)mkdOwnTrayView { return self.ownedTray; }
- (BOOL)mkdWindowlessTrayView { return self.windowlessTray; }
- (BOOL)wantsUpdateLayer { return self.windowlessTray; }
- (BOOL)acceptsFirstMouse:(NSEvent *)e { (void)e; return YES; }
- (void)updateLayer
{
	if (self.failUpdate)
		[NSException raise:@"FixtureRenderFailure"
		            format:@"updateLayer"];
	if (self.windowlessTray)
		self.layer.backgroundColor =
			(self.alternate ? NSColor.blueColor :
			                  NSColor.redColor).CGColor;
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
	                           inMode:NSEventTrackingRunLoopMode
	                          dequeue:YES];
	pt = [self convertPoint:up.locationInWindow fromView:nil];
	self.releaseInside = up && pt.x >= NSMinX(self.bounds) &&
	                     pt.x < NSMaxX(self.bounds) &&
	                     pt.y > NSMinY(self.bounds) &&
	                     pt.y <= NSMaxY(self.bounds);
}
@end

static void
pumpUntil(const char *phase, BOOL (^done)(void))
{
	if (!test_pump_app_until(done, 5.0)) {
		char msg[1024];

		snprintf(msg, sizeof(msg), "timed out waiting for %s: %s",
		         phase ? phase : "run loop work",
		         invoke("verify", ""));
		require(0, msg);
	}
}

static unsigned long
counter(const char *name)
{
	const char *reply = invoke("verify", ""), *p;
	char key[64];

	snprintf(key, sizeof(key), "%s=", name);
	p = strstr(reply, key);
	require(p != NULL, "missing counters");
	return strtoul(p + strlen(key), NULL, 10);
}

static void
drainPixels(mach_port_t receiver)
{
	pid_t owner = 0;
	uint64_t identity = 0;
	IOSurfaceRef frame = NULL;

	while (mkd_status_receive_pixels(receiver, 0, &owner, &identity, &frame,
	                                 NULL) == KERN_SUCCESS)
		CFRelease(frame);
}

static const char *
sendInput(uint64_t ident, int evType, double x, double y, double ts)
{
	NSString *arg = [NSString stringWithFormat:@"%llu %d %g %g %.6f 0",
	                                           ident, evType, x, y, ts];

	return invoke("remote-input", arg.UTF8String);
}

static void
expectInput(uint64_t ident, int evType, double x, double y, double ts,
            const char *msg)
{
	require(!strncmp(sendInput(ident, evType, x, y, ts), "PASS:", 5), msg);
}

static NSDictionary *
layoutSlotDict(uint64_t ident, NSRect frame, BOOL visible, CGFloat pedge,
               int hasPedge, CGFloat spacing, NSString *cell)
{
	NSMutableDictionary *d = [@{
		@"window": @(ident),
		@"frame": NSStringFromRect(frame),
		@"visible": @(visible),
		@"scale": @1
	} mutableCopy];

	if (cell)
		d[@"cell"] = cell;
	if (hasPedge)
		d[@"popup"] = @(pedge);
	if (spacing >= 0)
		d[@"popupSpacing"] = @(spacing);
	return d;
}

static NSWindow *
openOffscreenPopover(NSView *view, uint64_t watchId, NSPopover **popOut,
                     NSWindow **pwOut)
{
	NSPopover *pop = [NSPopover new];
	NSViewController *vc = [NSViewController new];
	NSWindow *pw = [[offscreenPopoverWinClass() alloc]
	    initWithContentRect:NSMakeRect(0, 0, 120, 80)
	              styleMask:NSWindowStyleMaskBorderless
	                backing:NSBackingStoreBuffered
	                  defer:YES];

	pw.releasedWhenClosed = NO;
	pop.animates = YES;
	vc.view = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 120, 80)];
	pop.contentViewController = vc;
	if (watchId) {
		localPopWatchId = watchId;
		localPopOpens = localPopCloses = 0;
	}
	popCap = (struct PopoverCapture){ .active = 1, .popWin = pw };
	[pop showRelativeToRect:view.bounds
	                 ofView:view
	          preferredEdge:NSRectEdgeMinY];
	popCap.active = 0;
	*popOut = pop;
	*pwOut = pw;
	return popCap.view ? popCap.view.window : nil;
}

static void
closeOffscreenPopover(NSPopover *pop, NSWindow *pw, int waitClose,
                      const char *ctx)
{
	[NSNotificationCenter.defaultCenter
	    postNotificationName:NSPopoverDidCloseNotification
	                  object:pop];
	if (waitClose)
		pumpUntil(ctx, ^BOOL {
			return localPopCloses >= 1;
		});
	else
		drain_all();
	require(pop.animates, ctx);
	[pw close];
}

static IOSurfaceRef
recvFrame(mach_port_t receiver, pid_t *owner, uint64_t *identity,
          const char *ctx, uint64_t matchId, size_t width)
{
	__block IOSurfaceRef got = NULL;

	pumpUntil(ctx ? ctx : "pixel frame", ^BOOL {
		IOSurfaceRef next = NULL;

		while (mkd_status_receive_pixels(receiver, 0, owner, identity,
		                                 &next, NULL) ==
		       KERN_SUCCESS) {
			if (!width || ((!matchId || *identity == matchId) &&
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
	return mkd_remote_encode(@[d]);
}

struct StatusFixture {
	mach_port_t receiver;
	void *library;
	NSString *directory;
	int closeLib;
	int restored;
};

static void
setupFixture(struct StatusFixture *fix, int withRecv, int closeOnExit)
{
	NSString *svc;

	fix->receiver = MACH_PORT_NULL;
	fix->library = NULL;
	fix->directory = nil;
	fix->closeLib = closeOnExit;
	fix->restored = 0;
	if (withRecv) {
		svc = mkd_remote_channel("org.makde.panel.status-pixels");
		require(mkd_status_pixels_listen(svc.UTF8String,
		                                 &fix->receiver) ==
		        KERN_SUCCESS,
		        "fixture receiver registration failed");
	}
	if (sharedRuntimeLib) {
		fix->library = sharedRuntimeLib;
		fix->closeLib = 0;
	} else {
		fix->library = dlopen(resolvedRuntime(), RTLD_NOW | RTLD_LOCAL);
	}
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
	if (!fix->restored) {
		invoke("restore", "");
		drain_all();
	}
	if (fix->receiver != MACH_PORT_NULL) {
		mkd_status_pixels_close(fix->receiver);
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

static unsigned long
surfaceInk(IOSurfaceRef f, size_t *topPtr)
{
	const unsigned char *p;
	size_t row, fy, fx;
	unsigned long sum = 0;

	IOSurfaceLock(f, kIOSurfaceLockReadOnly, NULL);
	p = (const unsigned char *)IOSurfaceGetBaseAddress(f);
	row = IOSurfaceGetBytesPerRow(f);
	*topPtr = SIZE_MAX;
	for (fy = 0; fy < IOSurfaceGetHeight(f); fy++)
		for (fx = 0; fx < IOSurfaceGetWidth(f); fx++)
			if (p[fy * row + fx * 4 + 3]) {
				sum += p[fy * row + fx * 4] +
				       p[fy * row + fx * 4 + 1] +
				       p[fy * row + fx * 4 + 2];
				if (*topPtr == SIZE_MAX)
					*topPtr = fy;
			}
	IOSurfaceUnlock(f, kIOSurfaceLockReadOnly, NULL);
	return sum;
}

static void
testHiddenItemOnly(void)
{
	struct StatusFixture fix;
	NSStatusItem *item;
	CustomStatusView *view;
	NSWindow *window;
	Ivar fwin = class_getInstanceVariable(NSStatusItem.class, "_fWindow");

	setupFixture(&fix, 1, 0);
	item = [NSStatusBar.systemStatusBar statusItemWithLength:22];
	item.autosaveName = [NSString stringWithFormat:@"mkd-hidden-test-%d",
	                                               getpid()];
	view = [[CustomStatusView alloc] initWithFrame:NSMakeRect(0, 0, 22, 22)];
	view.ownedTray = YES;
	view.windowlessTray = YES;
	test_status_set_view(item, view);
	window = object_getIvar(item, fwin);
	item.visible = NO;
	drain_all();
	[window orderOut:nil];
	window.contentView = nil;
	require(window && !window.visible, "hidden fixture still visible");
	@try {
		require(strncmp(invoke("set", fix.directory.UTF8String),
		                "ERROR", 5),
		        "hidden status set failed");
		require(itemState(item) && window.windowNumber == -1 &&
		        !item.visible,
		        "hidden item kept native backing or changed visibility");
		item.visible = YES;
		drain_all();
		require(window.windowNumber == -1 && !itemRegistered(item),
		        "show recreated native registration");
		item.visible = NO;
		require(strncmp(invoke("restore", ""), "ERROR", 5),
		        "hidden restoration failed");
		require(test_status_get_view(item) == view &&
		        object_getIvar(item, fwin) && !item.visible,
		        "hidden restoration changed view or visibility");
	} @finally {
		cleanupFixture(&fix);
		item.visible = YES;
		[NSStatusBar.systemStatusBar removeStatusItem:item];
	}
	puts("PASS: preexisting hidden item retires backing, rejects "
	     "recreation and restores view and visibility");
}

static void
testWindowlessTrayOnly(void)
{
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
	    statusItemWithLength:NSVariableStatusItemLength];
	item.visible = YES;
	view = [[CustomStatusView alloc] initWithFrame:NSMakeRect(0, 0, 22, 22)];
	view.ownedTray = YES;
	view.windowlessTray = YES;
	test_status_set_view(item, view);
	native = view.window;
	parent = view.superview;
	saved = view.frame;
	require(native && parent, "fixture native item missing");
	fixed = [view.heightAnchor constraintEqualToConstant:22];
	fixed.active = YES;
	before = [NSSet setWithArray:NSApp.windows];
	@try {
		uint64_t ownedIdentity, customIdentity, plainIdentity;
		NSString *layout, *customPress, *accessibleIdentity;
		NSString *down, *up, *rightDown, *rightUp;
		IOSurfaceRef surface = NULL, frame;
		__block pid_t owner = 0;
		__block uint64_t identity = 0;
		const unsigned char *bytes, *painted, *cellPixels;
		unsigned failed, failures, idleRenders, cellRenders, clicked;
		unsigned acted, accessibleActions, panelRenders, rendersBefore;
		size_t centre, top, frameWidth, first, last, y, x, it;
		int blue;
		CGFloat customWidth, customCell, customScale, plainWidth;
		CGFloat scale, wider, plainCell;
		__block CGFloat expectedPlainWidth;
		NSString *(^cellSlot)(id), *(^plainSlot)(CGFloat);
		IOSurfaceRef (^plainFrame)(const char *);
		NSEvent *previousEvent;
		static const unsigned types[] = { 3u, 8u, 9u, 22u };
		StatusAction *target;
		NSButton *button;
		NSView *wrapper, *wrapperParent;
		NSWindow *plainNative;
		Class buttonClass;
		NSSet *plainBefore;
		NSDictionary *plainState;
		unsigned long plainInk;
		const char *axReply;
		Ivar fwin = class_getInstanceVariable(NSStatusItem.class,
		                                      "_fWindow");

		require(strncmp(invoke("set", fix.directory.UTF8String),
		                "ERROR", 5),
		        "windowless status set failed");
		ownedIdentity =
			[itemState(item)[@"identity"] unsignedLongLongValue];
		require(ownedIdentity > UINT32_MAX,
		        "owned identity depends on a native model window");
		layout = [NSString stringWithFormat:@"%d 1000 800 48 1",
		                                    getpid()];
		invoke("remote-status-layout", layout.UTF8String);
		invoke("remote-layout",
		       slotPayload(ownedIdentity, NSZeroRect, NO,
		                   native.backingScaleFactor, nil, NO)
		           .UTF8String);
		@try {
			surface = recvFrame(fix.receiver, &owner, &identity,
			                    "initial owned tray frame", 0, 0);
		} @catch (NSException *ex) {
			fprintf(stderr, "first frame: view=%s frame=%s "
			                "window=%p\n%s",
			        object_getClassName(view),
			        NSStringFromRect(view.frame).UTF8String,
			        (__bridge void *)view.window,
			        invoke("verify", ""));
			@throw;
		}
		require(surface && owner == getpid() &&
		        identity == ownedIdentity && !view.window &&
		        !view.superview && !itemRegistered(item) &&
		        !object_getIvar(item, fwin),
		        "owner surface missing, identity changed, or native "
		        "model kept");
		item.visible = NO;
		drain_all();
		item.visible = YES;
		drain_all();
		require(!itemRegistered(item),
		        "showing a converted item registered it again");
		@try {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
			[view lockFocus];
			[view unlockFocus];
#pragma clang diagnostic pop
		} @catch (NSException *ex) {
			require(0, "converted view lockFocus threw");
		}
		require(!fixed.active &&
		        view.translatesAutoresizingMaskIntoConstraints &&
		        NSWidth(view.frame) == 30 &&
		        NSHeight(view.frame) == 48 &&
		        IOSurfaceGetWidth(surface) ==
		            (size_t)ceil(30 * native.backingScaleFactor),
		        "windowless KDE cell geometry or scale differs");
		CFRelease(surface);

		invoke("remote-layout",
		       slotPayload(ownedIdentity, NSMakeRect(970, 800, 30, 48),
		                   YES, native.backingScaleFactor, nil, NO)
		           .UTF8String);
		[view setNeedsDisplay:YES];
		drain_all();
		require(mkd_status_receive_pixels(fix.receiver, 0, &owner,
		                                  &identity, &surface, NULL) ==
		        MACH_RCV_TIMED_OUT,
		        "unchanged pixels were republished");

		view.alternate = YES;
		[view setNeedsDisplay:YES];
		surface = recvFrame(fix.receiver, &owner, &identity,
		                    "changed owned tray frame", 0, 0);
		require(surface &&
		        IOSurfaceLock(surface, kIOSurfaceLockReadOnly, NULL) ==
		            kIOReturnSuccess,
		        "changed view did not publish/lock");
		bytes = (const unsigned char *)IOSurfaceGetBaseAddress(surface);
		require(bytes[0] == 255 && bytes[2] == 0 && bytes[3] == 255,
		        "changed surface does not contain blue pixels");
		IOSurfaceUnlock(surface, kIOSurfaceLockReadOnly, NULL);
		CFRelease(surface);

		failed = (unsigned)counter("pixelFailures");
		view.failUpdate = YES;
		view.alternate = NO;
		[view setNeedsDisplay:YES];
		pumpUntil("updateLayer failure counter", ^BOOL {
			return counter("pixelFailures") > failed;
		});
		view.failUpdate = NO;
		[view setNeedsDisplay:YES];
		surface = recvFrame(fix.receiver, &owner, &identity,
		                    "recovery frame after updateLayer failure",
		                    0, 0);
		require(surface != NULL,
		        "content change after render failure did not recover");
		CFRelease(surface);

		view.alternate = YES;
		[view setNeedsDisplay:YES];
		CFRelease(recvFrame(fix.receiver, &owner, &identity,
		                    "pre-pressure alternate frame", 0, 0));
		test_mach_set_qlimit(fix.receiver, 1);
		rendersBefore = (unsigned)counter("pixelRenders");
		view.alternate = NO;
		[view setNeedsDisplay:YES];
		pumpUntil("queued frame render during pressure", ^BOOL {
			return counter("pixelRenders") > rendersBefore;
		});
		failures = (unsigned)counter("pixelFailures");
		view.alternate = YES;
		[view setNeedsDisplay:YES];
		pumpUntil("queue-pressure pixel failure counter", ^BOOL {
			return counter("pixelFailures") > failures;
		});
		require(mkd_status_receive_pixels(fix.receiver, 0, &owner,
		                                  &identity, &surface, NULL) ==
		        KERN_SUCCESS,
		        "queued frame missing during pressure test");
		CFRelease(surface);
		surface = recvFrame(fix.receiver, &owner, &identity,
		                    "queue-pressure retry frame", 0, 0);
		require(surface != NULL,
		        "queue-pressure retry did not publish the latest frame");
		CFRelease(surface);

		idleRenders = (unsigned)counter("pixelRenders");
		drain_all();
		require(counter("pixelRenders") == idleRenders &&
		        [[NSSet setWithArray:NSApp.windows] isSubsetOfSet:before] &&
		        strstr(invoke("verify", ""), "sourceContexts=0") != NULL,
		        "idle renders or source window/context leaked");
		invoke("restore", "");
		require(view.window == native && native.windowNumber > 0 &&
		        fixed.active && NSEqualRects(view.frame, saved),
		        "windowless owner restoration differs");
		native = view.window;
		parent = view.superview;
		require(itemRegistered(item),
		        "restored item is not registered with WindowServer again");

		view.ownedTray = NO;
		view.windowlessTray = NO;
		view.alternate = NO;
		view.layer.backgroundColor = nil;
		sink = [KVOSink new];
		[view addObserver:sink
		       forKeyPath:@"alternate"
		          options:0
		          context:NULL];
		require(strncmp(invoke("set", fix.directory.UTF8String),
		                "ERROR", 5),
		        "custom status set failed");
		customIdentity =
			[itemState(item)[@"identity"] unsignedLongLongValue];
		require(customIdentity > UINT32_MAX,
		        "custom identity depends on a native model window");
		invoke("remote-status-layout", layout.UTF8String);
		invoke("remote-layout",
		       slotPayload(customIdentity, NSMakeRect(970, 800, 30, 48),
		                   YES, native.backingScaleFactor, nil, NO)
		           .UTF8String);
		surface = recvFrame(fix.receiver, &owner, &identity,
		                    "custom frame", 0, 0);
		require(counter("raster") == 1 && !view.window &&
		        !view.superview &&
		        NSHeight(view.bounds) == NSHeight(saved),
		        "third-party custom view conversion or height differs");
		CFRelease(surface);

		view.alternate = YES;
		[view setNeedsDisplay:YES];
		surface = recvFrame(fix.receiver, &owner, &identity,
		                    "custom repaint", 0, 0);
		require(IOSurfaceLock(surface, kIOSurfaceLockReadOnly, NULL) ==
		        kIOReturnSuccess,
		        "custom repaint lock failed");
		painted = (const unsigned char *)IOSurfaceGetBaseAddress(surface);
		centre = (IOSurfaceGetHeight(surface) / 2) *
		         IOSurfaceGetBytesPerRow(surface);
		blue = painted[centre] == 255 && painted[centre + 2] == 0 &&
		       painted[centre + 3] == 255;
		IOSurfaceUnlock(surface, kIOSurfaceLockReadOnly, NULL);
		CFRelease(surface);
		require(blue, "custom drawRect: repaint did not reach the panel");

		failed = (unsigned)counter("pixelFailures");
		view.failDraw = YES;
		view.alternate = NO;
		[view setNeedsDisplay:YES];
		pumpUntil("drawRect failure counter", ^BOOL {
			return counter("pixelFailures") > failed;
		});
		view.failDraw = NO;
		[view setNeedsDisplay:YES];
		surface = recvFrame(fix.receiver, &owner, &identity,
		                    "recovery frame after drawRect failure",
		                    0, 0);
		require(surface != NULL,
		        "content change after drawing exception did not recover");
		CFRelease(surface);
		view.alternate = NO;

		customWidth = NSWidth(view.frame);
		customCell = customWidth + 10;
		customScale = native.backingScaleFactor;
		cellSlot = ^NSString *(id cell) {
			return slotPayload(customIdentity,
			                   NSMakeRect(970, 800, customCell, 48),
			                   YES, customScale, cell, NO);
		};
		invoke("remote-layout",
		       cellSlot(NSStringFromSize(NSMakeSize(customCell, 48)))
		           .UTF8String);
		CFRelease(recvFrame(fix.receiver, &owner, &identity,
		                    "custom cell", 0,
		                    (size_t)ceil(customCell * customScale)));
		require(NSWidth(view.frame) == customWidth,
		        "a host cell resized a custom view");
		cellRenders = (unsigned)counter("pixelRenders");
		invoke("remote-layout", cellSlot(@"{-4, 48}").UTF8String);
		invoke("remote-layout", cellSlot(@7).UTF8String);
		invoke("remote-layout", cellSlot(nil).UTF8String);
		drain_all();
		require(counter("pixelRenders") == cellRenders,
		        "a malformed cell changed the item");

		clicked = view.clicks;
		customPress = [NSString stringWithFormat:@"%llu 1 10 24 0 0",
		                                         customIdentity];
		require(!strncmp(invoke("remote-input", customPress.UTF8String),
		                 "PASS:", 5) &&
		        view.clicks == clicked + 1 &&
		        view.pressedAt.x ==
		            10 - round(5 * customScale) / customScale &&
		        view.pressedAt.y == NSMidY(view.bounds),
		        "custom remote-input failed or missed drawn view");
		previousEvent = NSApp.currentEvent;
		for (it = 0; it < TEST_LEN(types); ++it) {
			NSString *input = [NSString
			    stringWithFormat:@"%llu %u 10 24 1.25 -2.5",
			                     customIdentity, types[it]];

			require(!strncmp(invoke("remote-input",
			                        input.UTF8String),
			                 "PASS:", 5) &&
			        view.inputWasCurrent &&
			        NSApp.currentEvent == previousEvent,
			        "custom event delivery/currentEvent failed");
		}
		require(view.rightPresses == 1 && view.enters == 1 &&
		        view.exits == 1 && view.scrolls == 1 &&
		        fabs(view.lastDelta + 2.5) < 0.001 &&
		        view.pressedAt.x ==
		            10 - round(5 * customScale) / customScale &&
		        view.pressedAt.y == NSMidY(view.bounds),
		        "custom event routing, scroll delta, or press coords");
		[view removeObserver:sink forKeyPath:@"alternate"];
		sink = nil;
		[NSNotificationCenter.defaultCenter
		    postNotificationName:NSWindowWillCloseNotification
		                  object:native];
		require(!native.visible && !view.window &&
		        native.windowNumber == -1,
		        "raster close recreated its retired source");
		[native orderFrontRegardless];
		drain_all();
		require(!view.window && native.windowNumber == -1,
		        "retained raster recreated native backing");
		invoke("restore", "");
		require(view.window == native && view.superview == parent &&
		        fixed.active,
		        "custom view restoration differs");

		plain = [NSStatusBar.systemStatusBar
		    statusItemWithLength:NSVariableStatusItemLength];
		plain.visible = YES;
		plain.button.title = @"Plain";
		target = [StatusAction new];
		plain.button.target = target;
		plain.button.action = @selector(invoke:);
		drain_all();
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
		plainBefore = [NSSet setWithArray:NSApp.windows];
		require(strncmp(invoke("set", fix.directory.UTF8String),
		                "ERROR", 5),
		        "plain button set failed");
		plainState = itemState(plain);
		require(plainState != nil,
		        "lifecycle state entry unavailable");
		plainIdentity =
			[plainState[@"identity"] unsignedLongLongValue];
		require(plainIdentity > UINT32_MAX,
		        "plain item identity depends on its native window");
		wrapper = plainState[@"root"];
		invoke("remote-status-layout", layout.UTF8String);
		expectedPlainWidth = plainWidth;
		plainSlot = ^NSString *(CGFloat width) {
			expectedPlainWidth = width;
			return slotPayload(
				plainIdentity,
				NSMakeRect(900, 800, width, 48), YES, scale,
				NSStringFromSize(NSMakeSize(width, 48)), NO);
		};
		invoke("remote-layout", plainSlot(plainWidth).UTF8String);
		plainFrame = ^IOSurfaceRef(const char *phase) {
			return recvFrame(
				fix.receiver, &owner, &identity, phase,
				plainIdentity,
				(size_t)ceil(expectedPlainWidth * scale));
		};
		frame = plainFrame("initial plain button frame");
		require(!wrapper.superview && !button.window &&
		        [[NSSet setWithArray:NSApp.windows]
		            isSubsetOfSet:plainBefore] &&
		        IOSurfaceGetWidth(frame) ==
		            (size_t)ceil(plainWidth * scale) &&
		        IOSurfaceGetHeight(frame) == (size_t)ceil(48 * scale),
		        "plain button kept parent/window or cell size differs");
		top = 0;
		plainInk = surfaceInk(frame, &top);
		require(plainInk > 0 && top >= (size_t)(12 * scale),
		        "plain button is not drawn centred in its cell");
		CFRelease(frame);
		require(!itemRegistered(plain),
		        "a windowless plain button is still registered");

		accessibleIdentity = @(plainIdentity).stringValue;
		accessibleActions = actions;
		button.enabled = NO;
		require(!strncmp(invoke("remote-ax",
		                        accessibleIdentity.UTF8String),
		                 "ERROR:", 6) &&
		        actions == accessibleActions,
		        "disabled accessibility action ran");
		button.enabled = YES;
		axReply = invoke("remote-ax", accessibleIdentity.UTF8String);
		if (strncmp(axReply, "PASS:", 5))
			fprintf(stderr, "accessibility reply: %s", axReply);
		require(!strncmp(axReply, "PASS:", 5),
		        "accessibility press was refused after enabling");
		pumpUntil("accessibility press action after enable", ^BOOL {
			return actions == accessibleActions + 1;
		});
		require(!strncmp(invoke("remote-ax", "0 invalid"), "ERROR:", 6) &&
		        actions == accessibleActions + 1,
		        "malformed accessibility identity acted");
		plain.visible = NO;
		drain_all();
		require(!strncmp(invoke("remote-ax",
		                        accessibleIdentity.UTF8String),
		                 "ERROR:", 6),
		        "hidden item accepted accessibility action");
		plain.visible = YES;
		drain_all();
		require(!strncmp(invoke("remote-ax",
		                        accessibleIdentity.UTF8String),
		                 "PASS:", 5),
		        "accessibility press was refused after showing");
		pumpUntil("accessibility press action after show", ^BOOL {
			return actions == accessibleActions + 2;
		});

		acted = actions;
		down = [NSString stringWithFormat:@"%ld 1 10 24 1 0",
		                                  (long)plainIdentity];
		up = [NSString stringWithFormat:@"%ld 2 10 24 1.1 0",
		                                (long)plainIdentity];
		plain.visible = NO;
		drain_all();
		require(!strncmp(invoke("remote-input", down.UTF8String),
		                 "ERROR:", 6) &&
		        !strncmp(invoke("remote-input", up.UTF8String),
		                 "ERROR:", 6) &&
		        actions == acted,
		        "hidden item accepted queued pointer input");
		plain.visible = YES;
		drain_all();
		invoke("remote-layout",
		       slotPayload(plainIdentity, NSZeroRect, NO, scale, nil, NO)
		           .UTF8String);
		require(!strncmp(invoke("remote-input", down.UTF8String),
		                 "ERROR:", 6) &&
		        !strncmp(invoke("remote-input", up.UTF8String),
		                 "ERROR:", 6) &&
		        actions == acted,
		        "withdrawn slot accepted queued pointer input");
		invoke("remote-layout",
		       plainSlot(NSWidth(wrapper.frame)).UTF8String);
		require(!strncmp(invoke("remote-input", down.UTF8String),
		                 "PASS:", 5),
		        "withdrawal fixture press failed");
		invoke("remote-layout",
		       slotPayload(plainIdentity, NSZeroRect, NO, scale, nil, NO)
		           .UTF8String);
		invoke("remote-layout",
		       plainSlot(NSWidth(wrapper.frame)).UTF8String);
		require(!strncmp(invoke("remote-input", up.UTF8String),
		                 "PASS:", 5) &&
		        actions == acted,
		        "withdrawn press survived slot recreation");
		drain_all();
		drainPixels(fix.receiver);
		require(!strncmp(invoke("remote-input", down.UTF8String),
		                 "PASS:", 5) &&
		        actions == acted,
		        "plain button press failed or acted early");
		require(!button.isHighlighted && ![button.cell isHighlighted] &&
		        wrapper.layer.sublayers.count <= 1 &&
		        (!wrapper.layer.sublayers.count ||
		         wrapper.layer.sublayers[0] == button.layer),
		        "plain button created duplicate active state");
		drain_all();
		require(mkd_status_receive_pixels(fix.receiver, 0, &owner,
		                                  &identity, &frame, NULL) !=
		            KERN_SUCCESS,
		        "press without hover turned on Icon.active");
		require(!strncmp(invoke("remote-input", up.UTF8String),
		                 "PASS:", 5) &&
		        actions == acted + 1,
		        "plain button release did not send its action once");
		drain_all();
		require(mkd_status_receive_pixels(fix.receiver, 0, &owner,
		                                  &identity, &frame, NULL) !=
		            KERN_SUCCESS,
		        "release without hover republished pixels");
		{
			NSPopover *pop = nil;
			NSWindow *pw = nil;

			expectInput(plainIdentity, 8, 10, 24, 1.2,
			            "plain button hover enter failed");
			frame = plainFrame("plain button hover frame");
			require(surfaceInk(frame, &top) > plainInk,
			        "hover did not enable Icon.active");
			CFRelease(frame);

			(void)openOffscreenPopover(button, plainIdentity, &pop,
			                           &pw);
			pumpUntil("plain button popover open", ^BOOL {
				return localPopOpens >= 1;
			});
			expectInput(plainIdentity, 9, 10, 24, 1.3,
			            "plain button hover exit failed");
			frame = plainFrame("plain button exit while open");
			require(surfaceInk(frame, &top) == plainInk,
			        "Icon.active stayed on after exit while open");
			CFRelease(frame);
			require(localPopCloses == 0 && !pop.animates,
			        "pointer exit closed open popover state");
			closeOffscreenPopover(
				pop, pw, 1,
				"popover close did not restore animates");
		}

		rightDown = [NSString stringWithFormat:@"%ld 3 10 24 2 0",
		                                       (long)plainIdentity];
		rightUp = [NSString stringWithFormat:@"%ld 4 10 24 2.1 0",
		                                     (long)plainIdentity];
		invoke("remote-input", rightDown.UTF8String);
		invoke("remote-input", rightUp.UTF8String);
		require(actions == acted + 1,
		        "a right press acted without a right-mouse mask");
		[button sendActionOn:NSEventMaskLeftMouseUp |
		                     NSEventMaskRightMouseUp];
		invoke("remote-input", rightDown.UTF8String);
		invoke("remote-input", rightUp.UTF8String);
		require(actions == acted + 2,
		        "a right release did not act with a right-mouse mask");
		{
			/* Gesture-recognizer status button (Spotlight pattern):
			 * action == NULL, NSPressGestureRecognizer attached. */
			NSPressGestureRecognizer *gr =
				[[NSPressGestureRecognizer alloc]
					initWithTarget:target
						action:@selector(invoke:)];
			unsigned beforeGr = actions;
			NSString *gDown = [NSString
				stringWithFormat:@"%ld 1 10 24 3 0",
						 (long)plainIdentity];
			NSString *gUp = [NSString
				stringWithFormat:@"%ld 2 10 24 3.05 0",
						 (long)plainIdentity];

			gr.minimumPressDuration = 0.0;
			button.action = NULL;
			button.target = nil;
			[button addGestureRecognizer:gr];
			invoke("remote-input", gDown.UTF8String);
			invoke("remote-input", gUp.UTF8String);
			require(actions == beforeGr + 2,
			        "gesture-recognizer status button did not fire "
			        "began+ended");
			invoke("remote-input", gDown.UTF8String);
			invoke("remote-input", gUp.UTF8String);
			require(actions == beforeGr + 4,
			        "gesture-recognizer status button did not reset "
			        "for second click");
			[button removeGestureRecognizer:gr];

			/* Expanded-interface status item (Weather / SwiftUI
			 * MenuBarExtra pattern): action == NULL,
			 * expandedInterfaceDelegate attached. */
			if ([plain respondsToSelector:sel_registerName(
				       "setExpandedInterfaceDelegate:")]) {
				ExpandedInterfaceSink *sink =
					[ExpandedInterfaceSink new];
				NSString *eDown = [NSString
					stringWithFormat:@"%ld 1 10 24 10 0",
							 (long)plainIdentity];

				((void (*)(id, SEL, id))objc_msgSend)(
					plain,
					sel_registerName(
						"setExpandedInterfaceDelegate:"),
					sink);
				require(button.window != nil &&
				        button.window.windowNumber == -1,
				        "expanded-interface item lacked "
				        "windowless model");
				invoke("remote-input", eDown.UTF8String);
				require(sink.begins == 1 && sink.hadWindow &&
				        sink.hadScreen,
				        "expanded-interface session failed "
				        "or missed window/screen");
				invoke("remote-popup-close", "");
				require(sink.ends == 1,
				        "remote-popup-close did not end "
				        "expanded-interface session");
				{
					unsigned long lay0, lay1;
					CGFloat w0 = NSWidth(wrapper.frame);
					NSString *prevTitle = button.title;

					drain_all();
					drainPixels(fix.receiver);
					lay0 = counter("layouts");
					button.title = @"13\xc2\xb0 C wider weather";
					pumpUntil("expanded-interface width update",
					          ^BOOL {
						          return NSWidth(wrapper.frame) >
						                 w0 + 1.0;
					          });
					drainPixels(fix.receiver);
					test_pump_app_until(^BOOL {
						return NO;
					}, 0.25);
					drainPixels(fix.receiver);
					lay1 = counter("layouts");
					require(NSWidth(wrapper.frame) > w0 + 1.0 &&
					        wrapper.superview != nil &&
					        fabs(NSWidth(wrapper.superview.frame) -
					             NSWidth(wrapper.frame)) < 0.5 &&
					        lay1 - lay0 <= 5,
					        "expanded-interface width change spun "
					        "layout or desynced model container");
					button.title = prevTitle;
					drain_all();
					drainPixels(fix.receiver);
				}
				((void (*)(id, SEL, id))objc_msgSend)(
					plain,
					sel_registerName(
						"setExpandedInterfaceDelegate:"),
					nil);
				require(button.window == nil,
				        "clearing expandedInterfaceDelegate "
				        "kept windowless model");
			}
			button.target = target;
			button.action = @selector(invoke:);
		}
		drainPixels(fix.receiver);

		plain.button.title = @"Plain and longer";
		drain_all();
		wider = NSWidth(wrapper.frame);
		require(wider > plainWidth,
		        "a windowless plain button did not follow title length");
		invoke("remote-layout", plainSlot(wider).UTF8String);
		frame = plainFrame("wider plain button frame");
		require(IOSurfaceGetWidth(frame) == (size_t)ceil(wider * scale),
		        "a wider plain button kept its old cell");
		CFRelease(frame);

		plainCell = ceil(wider) + 16;
		expectedPlainWidth = plainCell;
		invoke("remote-layout",
		       slotPayload(plainIdentity,
		                   NSMakeRect(900, 800, plainCell, 48), YES,
		                   scale,
		                   NSStringFromSize(NSMakeSize(plainCell, 48)),
		                   NO)
		           .UTF8String);
		frame = plainFrame("centered plain button host cell frame");
		frameWidth = IOSurfaceGetWidth(frame);
		first = SIZE_MAX;
		last = 0;
		IOSurfaceLock(frame, kIOSurfaceLockReadOnly, NULL);
		cellPixels =
			(const unsigned char *)IOSurfaceGetBaseAddress(frame);
		for (y = 0; y < IOSurfaceGetHeight(frame); y++)
			for (x = 0; x < frameWidth; x++)
				if (cellPixels[y * IOSurfaceGetBytesPerRow(frame) +
				               x * 4 + 3]) {
					if (x < first)
						first = x;
					if (x > last)
						last = x;
				}
		IOSurfaceUnlock(frame, kIOSurfaceLockReadOnly, NULL);
		CFRelease(frame);
		require(frameWidth == (size_t)ceil(plainCell * scale) &&
		        first != SIZE_MAX && first >= (size_t)(7 * scale) &&
		        labs((long)first - (long)(frameWidth - 1 - last)) <=
		            (long)ceil(scale) + 1,
		        "plain button ignored or not centred in its host cell");

		localTrayRaw = nil;
		objc_setAssociatedObject(button, sel_registerName("mkdTrayApplet"),
		                         @"keyboard",
		                         OBJC_ASSOCIATION_RETAIN_NONATOMIC);
		[button setNeedsDisplay:YES];
		pumpUntil("tray-surfaces keyboard applet announcement", ^BOOL {
			return [localTrayRaw
			    containsString:@"\"applet\":\"keyboard\""];
		});
		invoke("remote-layout",
		       slotPayload(plainIdentity,
		                   NSMakeRect(900, 800, wider, 48), YES, scale,
		                   nil, YES)
		           .UTF8String);
		drain_all();
		panelRenders = (unsigned)counter("pixelRenders");
		plain.button.title = @"Plain";
		drain_all();
		require(counter("pixelRenders") == panelRenders &&
		        strstr(invoke("verify", ""), "=panel") != NULL,
		        "a panel-drawn plain button still renders");
		objc_setAssociatedObject(button, sel_registerName("mkdTrayApplet"),
		                         nil, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
		{
			NSPopover *pop = nil;
			NSWindow *pw = nil;
			NSWindow *an = openOffscreenPopover(button, 0, &pop,
			                                    &pw);

			require(popCap.called == 1 && !pop.animates &&
			        an != nil && an.windowNumber == -1 &&
			        an.level == kCGStatusWindowLevel + 2 &&
			        pw.windowNumber == -1,
			        "non-applet tray NSPopover did not suppress "
			        "animation or raise anchor level offscreen");
			closeOffscreenPopover(
				pop, pw, 0,
				"NSPopoverDidCloseNotification did not "
				"restore animates");
		}
		{
			NSNotificationCenter *wsnc =
				NSWorkspace.sharedWorkspace.notificationCenter;
			unsigned long lay0;
			NSString *prevTitle = plain.button.title;

			drain_all();
			[wsnc postNotificationName:
				      NSWorkspaceSessionDidResignActiveNotification
			                    object:NSWorkspace.sharedWorkspace];
			[wsnc postNotificationName:NSWorkspaceWillSleepNotification
			                    object:NSWorkspace.sharedWorkspace];
			drain_all();
			lay0 = counter("layouts");
			plain.button.title = @"Changed While Sleeping";
			test_pump_app_until(^BOOL {
				return NO;
			}, 0.15);
			require(counter("layouts") == lay0,
			        "status runtime ran layouts while sleeping");
			[wsnc postNotificationName:NSWorkspaceDidWakeNotification
			                    object:NSWorkspace.sharedWorkspace];
			test_pump_app_until(^BOOL {
				return NO;
			}, 0.15);
			require(counter("layouts") == lay0,
			        "status runtime woke during DarkWake while "
			        "session inactive");
			[wsnc postNotificationName:
				      NSWorkspaceSessionDidBecomeActiveNotification
			                    object:NSWorkspace.sharedWorkspace];
			pumpUntil("status runtime wake layout flush", ^BOOL {
				return counter("layouts") > lay0;
			});
			plain.button.title = prevTitle;
			drain_all();
		}
		invoke("restore", "");
		require(button.window && button.window != plainNative &&
		        plain.button == button &&
		        object_getClass(button) == buttonClass &&
		        !strncmp(invoke("remote-ax",
		                        accessibleIdentity.UTF8String),
		                 "ERROR:", 6) &&
		        !wrapper.appearance && itemRegistered(plain),
		        "plain button restoration differs or kept panel state");
		require(strncmp(invoke("set", fix.directory.UTF8String),
		                "ERROR", 5),
		        "plain close fixture set failed");
		[NSStatusBar.systemStatusBar removeStatusItem:plain];
		plain = nil;
		invoke("refresh", "");
		require(!strncmp(invoke("remote-ax",
		                        accessibleIdentity.UTF8String),
		                 "ERROR:", 6),
		        "removed item accepted a stale accessibility request");
		invoke("restore", "");
		/* Custom NSStatusItem.view with custom NSResponder (SystemUIServer
		 * MenuExtraViewController pattern): retiring/restoring must keep
		 * nextResponder intact so mouseDown: reaches the controller. */
		{
			NSDictionary *(*stFn)(id) = dlsym(
				sharedRuntimeLib, "mkd_status_lifecycle_state");
			NSStatusItem *respItem = [NSStatusBar.systemStatusBar
				statusItemWithLength:24];
			NSView *respView = [[NSView alloc]
				initWithFrame:NSMakeRect(0, 0, 24, 22)];
			CustomResponderSink *respSink =
				[CustomResponderSink new];
			NSNumber *respIdNum;
			uint64_t respId;
			NSString *respDown;

			require(stFn != NULL, "lifecycle state symbol missing");
			respItem.view = respView;
			[respView setNextResponder:respSink];
			require(respView.nextResponder == respSink,
			        "custom responder setup lost nextResponder");
			require(strncmp(invoke("set", fix.directory.UTF8String),
			                "ERROR", 5),
			        "custom responder set failed");
			require(respView.nextResponder == respSink,
			        "retiring custom status view cleared "
			        "nextResponder");
			respIdNum = stFn(respItem)[@"identity"];
			require(respIdNum != nil,
			        "custom responder status item missing identity");
			respId = respIdNum.unsignedLongLongValue;
			invoke("remote-layout",
			       slotPayload(respId, NSMakeRect(900, 800, 24, 48),
			                   YES, scale, nil, NO)
			           .UTF8String);
			respDown = [NSString
				stringWithFormat:@"%llu 1 12 11 10 0", respId];
			invoke("remote-input", respDown.UTF8String);
			require(respSink.clicks == 1,
			        "custom responder did not receive mouseDown");
			invoke("restore", "");
			require(respView.nextResponder == respSink,
			        "restoring custom status view cleared "
			        "nextResponder");
			[NSStatusBar.systemStatusBar removeStatusItem:respItem];
		}
		/* ControlCenter hosted-scene representative selection and
		 * ControlCenterItemSceneAction.toggle delivery (Timer/Clock). */
		{
			void *(*repFn)(void *) = dlsym(
				sharedRuntimeLib,
				"mkd_status_scene_representative");
			int (*pressFn)(void *, int) = dlsym(
				sharedRuntimeLib, "mkd_status_scene_press");
			void *bb = dlopen(
				"/System/Library/PrivateFrameworks/"
				"BaseBoard.framework/BaseBoard",
				RTLD_LAZY);
			MockSceneWindow *bgWin = [MockSceneWindow new];
			MockSceneWindow *liveWin = [MockSceneWindow new];
			MockHostedViewScene *bgSc = [MockHostedViewScene new];
			MockHostedViewScene *liveSc = [MockHostedViewScene new];
			MockFBSScene *bgFb = [MockFBSScene new];
			MockFBSScene *liveFb = [MockFBSScene new];
			MockCCSceneSettings *bgSt = [MockCCSceneSettings new];
			MockCCSceneSettings *liveSt = [MockCCSceneSettings new];
			MockControlCenterItemSceneDelegateProxy *proxy =
				[MockControlCenterItemSceneDelegateProxy new];
			MockSceneContentView *scv = [MockSceneContentView new];

			require(repFn && pressFn,
			        "scene representative/press symbols missing");
			bgWin.windowNumber = 100;
			liveWin.windowNumber = 101;
			liveSt.controlCenterItemIsLiveInstance = YES;
			liveSt.controlCenterItemIsOnCurrentSpace = YES;
			bgFb.settings = bgSt;
			liveFb.settings = liveSt;
			proxy.shouldHandle = YES;
			liveFb.obs = @[
				[[MockFBSSceneObserverWrap alloc]
					initWithObserver:proxy]
			];
			bgSc.fbs = bgFb;
			liveSc.fbs = liveFb;
			[bgWin attachScene:bgSc];
			[liveWin attachScene:liveSc];
			require(repFn((__bridge void *)@[bgWin, liveWin]) ==
			        (__bridge void *)liveWin,
			        "scene representative ignored "
			        "controlCenterItemIsLiveInstance");
			scv.mockWin = liveWin;
			if (bb && objc_getClass("BSMutableSettings") &&
			    objc_getClass("BSAction")) {
				require(pressFn((__bridge void *)scv, 0) == 1 &&
				        proxy.handledCount == 1 &&
				        scv.axPresses == 0 &&
				        [proxy.lastPayload
					    containsString:@"\"toggle\""] &&
				        [proxy.lastPayload
					    containsString:@"\"fromTouch\":false"],
				        "scene press did not deliver "
				        "ControlCenterItemSceneAction.toggle");
				proxy.shouldHandle = NO;
				require(pressFn((__bridge void *)scv, 0) == 1 &&
				        proxy.handledCount == 2 &&
				        scv.axPresses == 1,
				        "unhandled scene action did not fall "
				        "back to accessibilityPerformPress");
			}
		}
	} @finally {
		if (sink)
			[view removeObserver:sink forKeyPath:@"alternate"];
		if (plain)
			[NSStatusBar.systemStatusBar removeStatusItem:plain];
		cleanupFixture(&fix);
		[NSStatusBar.systemStatusBar removeStatusItem:item];
	}
	puts("PASS: windowless owned, custom and plain-button status items "
	     "publish changed IOSurfaces, suppress identical pixels, create no "
	     "source window/context, judge presses and restore their native "
	     "parents and constraints");
}

static int
countHostedPanelClasses(void)
{
	int total = objc_getClassList(NULL, 0), i, found = 0;
	__unsafe_unretained Class *classes;

	classes = total > 0 ?
	              (__unsafe_unretained Class *)calloc((size_t)total,
	                                                  sizeof(*classes)) :
	              NULL;
	if (!classes)
		return 0;
	total = objc_getClassList(classes, total);
	for (i = 0; i < total; i++)
		if (!strncmp(class_getName(classes[i]), "MKDHostedPanel",
		             sizeof("MKDHostedPanel") - 1))
			++found;
	free(classes);
	return found;
}

static void registerBannerClasses(void);

static void
checkOffscreenPopoverCase(NSView *view, uint64_t identity, CGRect slot,
                          CGRect scr, CGFloat pedge, CGFloat spacing,
                          int top, int finiteEdge)
{
	NSDictionary *entry = layoutSlotDict(identity, slot, YES, pedge,
	                                     finiteEdge, spacing, @"{52, 40}");
	NSPopover *pop = nil;
	NSWindow *pw = nil, *an;
	struct mkd_popup_anchor anc;
	struct PopupMargin zm = { 0, 0, 0, 0 };
	CGPoint wantPt;
	CGFloat wantMinY, wantMaxY;

	invoke("remote-layout",
	       [(NSString *)mkd_remote_encode(@[entry]) UTF8String]);
	an = openOffscreenPopover(view, identity, &pop, &pw);
	require(popCap.called == 1 && an != nil &&
	        !strncmp(class_getName(an.class), "MKDStatusAnchor_",
	                 sizeof("MKDStatusAnchor_") - 1) &&
	        an.windowNumber == -1 && pw.windowNumber == -1 &&
	        an.level == kCGStatusWindowLevel + 2 && !pop.animates,
	        "offscreen NSPopover anchor/level/animates mismatch");
	require(popCap.edge == (top ? NSRectEdgeMinY : NSRectEdgeMaxY),
	        "offscreen NSPopover edge flip mismatch");
	if (finiteEdge && !top) {
		wantMinY = CGRectGetMinY(slot);
		wantMaxY = pedge > CGRectGetMaxY(slot) ? pedge :
		                                         CGRectGetMaxY(slot);
	} else if (finiteEdge && top) {
		wantMinY = pedge < CGRectGetMinY(slot) ? pedge :
		                                         CGRectGetMinY(slot);
		wantMaxY = CGRectGetMaxY(slot);
	} else {
		wantMinY = CGRectGetMinY(slot);
		wantMaxY = CGRectGetMaxY(slot);
	}
	require(fabs(NSMinY(an.frame) - wantMinY) < 1.0 &&
	        fabs(NSMaxY(an.frame) - wantMaxY) < 1.0,
	        "offscreen NSPopover anchor frame pedge mismatch");
	anc = (struct mkd_popup_anchor){
		slot, scr,
		finiteEdge ? pedge :
		             (top ? CGRectGetMinY(slot) : CGRectGetMaxY(slot)),
		spacing, top, MKD_POPUP_ALIGN_LEFT
	};
	wantPt = mkd_popup_place(&anc, pw.frame.size, zm);
	require(fabs(NSMinX(pw.frame) - wantPt.x) < 1.0 &&
	        fabs(NSMaxY(pw.frame) - wantPt.y) < 1.0,
	        "offscreen NSPopover placement deviated from mkd_popup_place");
	pumpUntil("offscreen popover popup-state open", ^BOOL {
		return localPopOpens >= 1;
	});
	closeOffscreenPopover(
		pop, pw, 1,
		"offscreen NSPopoverDidCloseNotification did not restore "
		"animates");
}

static void
checkOffscreenCancelReplay(CustomStatusView *view, uint64_t identity,
                           CustomStatusView *view2, uint64_t identity2,
                           CGRect slot, CGRect slot2, CGFloat pedge)
{
	MKDMockPopupMenu *menu = [[MKDMockPopupMenu alloc] initWithTitle:@"Pop"];
	NSDictionary *s1 =
		layoutSlotDict(identity, slot, YES, pedge, 1, 8, @"{52, 40}");
	NSString *layoutBoth = mkd_remote_encode(@[
		s1, layoutSlotDict(identity2, slot2, YES, pedge, 1, 8,
		                   @"{52, 40}")
	]);
	NSString *layoutHide2 = mkd_remote_encode(@[
		s1, layoutSlotDict(identity2, slot2, NO, pedge, 1, 8,
		                   @"{52, 40}")
	]);
	double ts = NSProcessInfo.processInfo.systemUptime + 1.0;
	unsigned c1, c2, r2;

	[menu addItemWithTitle:@"One" action:nil keyEquivalent:@""];
	invoke("remote-layout", layoutBoth.UTF8String);

	/* 1. Normal cancel-replay + duplicate down/up suppression. */
	c2 = view2.clicks;
	menu.onTrack = ^{
		expectInput(identity2, 1, 26, 20, ts,
		            "cancel-replay capture down failed");
		expectInput(identity2, 2, 26, 20, ts + 0.02,
		            "cancel-replay capture up failed");
	};
	[menu popUpMenuPositioningItem:menu.itemArray.firstObject
	                    atLocation:NSZeroPoint
	                        inView:view];
	drain_all();
	require(view2.clicks == c2 + 1,
	        "offscreen cancel-replay did not fire item2");
	expectInput(identity2, 1, 26, 20, ts, "dup down failed");
	expectInput(identity2, 2, 26, 20, ts + 0.02, "dup up failed");
	require(view2.clicks == c2 + 1,
	        "st_replay_dup failed to suppress duplicate down/up");
	expectInput(identity2, 1, 26, 20, ts + 1.0, "post-clear down failed");
	require(view2.clicks == c2 + 2,
	        "click after cleared st_replayed was dropped");

	/* 2. Different item does not match or clear st_replayed. */
	ts += 2.0;
	c1 = view.clicks;
	c2 = view2.clicks;
	menu.onTrack = ^{
		sendInput(identity2, 1, 26, 20, ts);
	};
	[menu popUpMenuPositioningItem:nil atLocation:NSZeroPoint inView:view];
	drain_all();
	require(view2.clicks == c2 + 1, "replay #2 failed");
	sendInput(identity, 1, 26, 20, ts);
	sendInput(identity, 2, 26, 20, ts + 0.02);
	require(view.clicks == c1 + 1,
	        "st_replay_dup wrongly suppressed different item");
	sendInput(identity2, 1, 26, 20, ts);
	require(view2.clicks == c2 + 1,
	        "different item cleared st_replayed for item2");

	/* 3. Different button clears st_replayed and delivers right click. */
	ts += 2.0;
	c2 = view2.clicks;
	r2 = view2.rightPresses;
	menu.onTrack = ^{
		sendInput(identity2, 1, 26, 20, ts);
	};
	[menu popUpMenuPositioningItem:nil atLocation:NSZeroPoint inView:view];
	drain_all();
	require(view2.clicks == c2 + 1, "replay #3 failed");
	sendInput(identity2, 3, 26, 20, ts);
	sendInput(identity2, 4, 26, 20, ts + 0.02);
	require(view2.rightPresses == r2 + 1,
	        "st_replay_dup wrongly suppressed different button");
	sendInput(identity2, 1, 26, 20, ts);
	require(view2.clicks == c2 + 2,
	        "different button did not clear st_replayed");

	/* 4. Expired down/up timestamp windows bypass st_replay_dup. */
	ts += 2.0;
	c2 = view2.clicks;
	menu.onTrack = ^{
		sendInput(identity2, 1, 26, 20, ts);
	};
	[menu popUpMenuPositioningItem:nil atLocation:NSZeroPoint inView:view];
	drain_all();
	require(view2.clicks == c2 + 1, "replay #4 failed");
	sendInput(identity2, 1, 26, 20, ts + 0.02);
	require(view2.clicks == c2 + 2,
	        "st_replay_dup suppressed expired-ts down event");

	ts += 2.0;
	c2 = view2.clicks;
	menu.onTrack = ^{
		sendInput(identity2, 1, 26, 20, ts);
	};
	[menu popUpMenuPositioningItem:nil atLocation:NSZeroPoint inView:view];
	drain_all();
	require(view2.clicks == c2 + 1, "replay #4b failed");
	sendInput(identity2, 1, 26, 20, ts);
	sendInput(identity2, 2, 26, 20, ts + 0.6);
	require(view2.clicks == c2 + 1,
	        "st_replay_dup phase-1 down mismatch");

	/* 5. Hidden item before dispatch_st_replay skips delivery. */
	ts += 2.0;
	c2 = view2.clicks;
	menu.onTrack = ^{
		sendInput(identity2, 1, 26, 20, ts);
		invoke("remote-layout", layoutHide2.UTF8String);
	};
	[menu popUpMenuPositioningItem:nil atLocation:NSZeroPoint inView:view];
	drain_all();
	require(view2.clicks == c2,
	        "dispatch_st_replay delivered click to hidden item");
	invoke("remote-layout", layoutBoth.UTF8String);

	/* 6. Already-handled before dispatch_st_replay skips duplicate. */
	ts += 2.0;
	c2 = view2.clicks;
	menu.onTrack = ^{
		sendInput(identity2, 1, 26, 20, ts);
	};
	[menu popUpMenuPositioningItem:nil atLocation:NSZeroPoint inView:view];
	sendInput(identity2, 1, 26, 20, ts);
	require(view2.clicks == c2 + 1,
	        "pre-dispatch direct remote-input did not deliver");
	drain_all();
	require(view2.clicks == c2 + 1,
	        "dispatch_st_replay double-fired already-handled click");

	/* 7. Stale gen (restore before async dispatch) skips delivery. */
	ts += 2.0;
	c2 = view2.clicks;
	menu.onTrack = ^{
		sendInput(identity2, 1, 26, 20, ts);
	};
	[menu popUpMenuPositioningItem:nil atLocation:NSZeroPoint inView:view];
	invoke("restore", "");
	drain_all();
	require(view2.clicks == c2,
	        "dispatch_st_replay delivered click across stale gen");
}

/* Deterministic offscreen bottom-popup harness: ModuleWindow placement/pinning,
 * swizzled NSPopover (top & bottom, finite & NaN pedge), and mock
 * mkd_popup_session cancel-replay + exhaustive st_replay_dup edge cases. */
static void
testBottomPopups(void)
{
	struct StatusFixture fix;
	Class modCls;
	NSStatusItem *item = nil, *item2 = nil;
	CustomStatusView *view = nil, *view2 = nil;
	NSWindow *native = nil, *modWin = nil, *modWin2 = nil, *modWin3 = nil;
	NSView *card = nil, *card2 = nil, *card3 = nil;
	uint64_t identity = 0, identity2 = 0;
	CGRect scr = NSScreen.mainScreen.frame;
	CGRect slot = CGRectMake(CGRectGetMinX(scr) + 900,
	                         CGRectGetMinY(scr) + 8, 52, 40);
	CGRect slot2 = CGRectMake(CGRectGetMinX(scr) + 840,
	                          CGRectGetMinY(scr) + 8, 52, 40);
	CGRect topSlot = CGRectMake(CGRectGetMinX(scr) + 900,
	                            CGRectGetMaxY(scr) - 48, 52, 40);
	CGFloat pedge = CGRectGetMinY(scr) + 56;
	CGFloat topEdge = CGRectGetMaxY(scr) - 56;
	NSString *payload, *down, *up;

	registerBannerClasses();
	modCls = objc_getClass("ControlCenterApp.ModuleWindow");
	require(modCls != Nil, "ModuleWindow test class missing");
	setupFixture(&fix, 1, 0);
	test_write_bar_json(fix.directory, @{
		@"location": @"bottom",
		@"thickness": @48,
		@"integrated": @YES,
		@"customViews": @YES
	});
	item = [NSStatusBar.systemStatusBar statusItemWithLength:30];
	item.visible = YES;
	view = [[CustomStatusView alloc] initWithFrame:NSMakeRect(0, 0, 30, 22)];
	test_status_set_view(item, view);
	item2 = [NSStatusBar.systemStatusBar statusItemWithLength:30];
	item2.visible = YES;
	view2 = [[CustomStatusView alloc]
	    initWithFrame:NSMakeRect(0, 0, 30, 22)];
	test_status_set_view(item2, view2);
	drain_all();
	native = view.window;
	require(native && native.windowNumber > 0,
	        "bottom fixture native window missing");
	@try {
		const char *rep;

		require(strncmp(invoke("set", fix.directory.UTF8String),
		                "ERROR", 5),
		        "bottom fixture set failed");
		identity = [itemState(item)[@"identity"] unsignedLongLongValue];
		identity2 =
			[itemState(item2)[@"identity"] unsignedLongLongValue];
		require(identity > 0 && identity2 > 0 && identity2 != identity,
		        "bottom fixture item identities missing");
		localPopWatchId = identity;
		localPopOpens = localPopCloses = 0;

		payload = mkd_remote_encode(@[@{
			@"window": @(identity),
			@"frame": NSStringFromRect(slot),
			@"visible": @YES,
			@"scale": @1,
			@"cell": @"{52, 40}",
			@"popup": @(pedge),
			@"popupSpacing": @8
		}]);
		invoke("remote-layout", payload.UTF8String);

		down = [NSString stringWithFormat:@"%llu 1 26 20 1 0",
		                                  identity];
		up = [NSString stringWithFormat:@"%llu 2 26 20 1.1 0",
		                                identity];
		rep = invoke("remote-input", down.UTF8String);
		if (strncmp(rep, "PASS:", 5))
			fprintf(stderr, "bottom press reply: %s", rep);
		require(!strncmp(rep, "PASS:", 5), "bottom press failed");
		require(!strncmp(invoke("remote-input", up.UTF8String),
		                 "PASS:", 5),
		        "bottom release failed");

		modWin = [[modCls alloc]
		    initWithContentRect:NSMakeRect(0, 0, 300, 300)
		              styleMask:NSWindowStyleMaskBorderless
		                backing:NSBackingStoreBuffered
		                  defer:YES];
		modWin.releasedWhenClosed = NO;
		card = [[NSView alloc]
		    initWithFrame:NSMakeRect(20, 40, 260, 240)];
		[modWin.contentView addSubview:card];
		[modWin setFrameTopLeftPoint:
		    NSMakePoint(CGRectGetMinX(slot),
		                CGRectGetMaxY(slot) + 300)];
		require(modWin.windowNumber == -1 &&
		        fabs(NSMaxY(modWin.frame) -
		             (pedge + 8 + 300 - 40)) < 1.0,
		        "bottom ModuleWindow initial placement missed pedge");

		[card setFrame:NSMakeRect(20, 40, 260, 360)];
		[modWin setFrame:NSMakeRect(NSMinX(modWin.frame), 100,
		                            300, 420)
		         display:NO];
		require(modWin.windowNumber == -1 &&
		        fabs(NSMaxY(modWin.frame) -
		             (pedge + 8 + 420 - 40)) < 1.0,
		        "bottom ModuleWindow setFrame:display: resize "
		        "did not stay pinned to pedge");

		require(!strncmp(invoke("remote-input", down.UTF8String),
		                 "PASS:", 5) &&
		        !strncmp(invoke("remote-input", up.UTF8String),
		                 "PASS:", 5),
		        "second bottom press/release failed");
		[native.contentView addSubview:view];
		modWin2 = [[modCls alloc]
		    initWithContentRect:NSMakeRect(0, 400, 280, 260)
		              styleMask:NSWindowStyleMaskBorderless
		                backing:NSBackingStoreBuffered
		                  defer:YES];
		modWin2.releasedWhenClosed = NO;
		card2 = [[NSView alloc]
		    initWithFrame:NSMakeRect(16, 30, 248, 210)];
		[modWin2.contentView addSubview:card2];
		[modWin2 setFrameTopLeftPoint:
		    NSMakePoint(NSMinX(native.frame), NSMinY(native.frame))];
		[view removeFromSuperview];
		require(modWin2.windowNumber == -1 &&
		        fabs(NSMaxY(modWin2.frame) -
		             (pedge + 8 + 260 - 30)) < 1.0,
		        "bottom ModuleWindow native frame translation "
		        "missed pedge");

		require(!strncmp(invoke("remote-input", down.UTF8String),
		                 "PASS:", 5) &&
		        !strncmp(invoke("remote-input", up.UTF8String),
		                 "PASS:", 5),
		        "third bottom press/release failed");
		modWin3 = [[modCls alloc]
		    initWithContentRect:NSMakeRect(0, 0, 656, 964)
		              styleMask:NSWindowStyleMaskBorderless
		                backing:NSBackingStoreBuffered
		                  defer:YES];
		modWin3.releasedWhenClosed = NO;
		card3 = [[NSView alloc]
		    initWithFrame:NSMakeRect(166.5, 434.5, 304, 496)];
		[modWin3.contentView addSubview:card3];
		[modWin3 orderFront:nil];
		require(modWin3.windowNumber == -1 && modWin3.alphaValue > 0.5 &&
		        fabs(NSMinY(modWin3.frame) + 434.5 - (pedge + 8)) < 1.0,
		        "full-height bottom ModuleWindow orderWindow "
		        "did not pin card bottom or held alpha");

		[modWin3 setFrameOrigin:NSMakePoint(200, 100)];
		require(fabs(NSMinY(modWin3.frame) + 434.5 - (pedge + 8)) < 1.0,
		        "full-height bottom ModuleWindow setFrameOrigin: "
		        "did not stay pinned to pedge");

		[card3 setFrame:NSMakeRect(166.5, 610.5, 304, 320)];
		require(fabs(NSMinY(modWin3.frame) + 610.5 - (pedge + 8)) < 1.0,
		        "full-height bottom ModuleWindow content subview "
		        "resize did not stay pinned to pedge");

		[card3 setFrameOrigin:NSMakePoint(150.5, 600.5)];
		require(fabs(NSMinY(modWin3.frame) + 600.5 - (pedge + 8)) < 1.0,
		        "moving content without resizing lost anchor");
		[card3 setFrameOrigin:NSMakePoint(166.5, 610.5)];

		[card3 setHidden:YES];
		[modWin3 setFrameTopLeftPoint:NSMakePoint(0, 900)];
		require(fabs(NSMinY(modWin3.frame) + 610.5 - (pedge + 8)) < 1.0,
		        "full-height bottom ModuleWindow jumped on "
		        "transient unsettled layout");

		[modWin3 orderOut:nil];
		require(!modWin3.visible && modWin3.windowNumber == -1,
		        "ModuleWindow orderOut did not hide");
		pumpUntil("popup-state fallback open/close notifications",
		          ^BOOL {
			          return localPopOpens >= 1 &&
			                 localPopCloses >= 1;
		          });
		require(strncmp(invoke("set", fix.directory.UTF8String),
		                "ERROR", 5) &&
		        [itemState(item)[@"identity"] unsignedLongLongValue] ==
		            identity,
		        "in-place re-set failed or changed identity");

		/* Offscreen NSPopover proofs: bottom/top x finite/NaN pedge. */
		checkOffscreenPopoverCase(view, identity, slot, scr, pedge, 8,
		                          0, 1);
		checkOffscreenPopoverCase(view, identity, slot, scr, NAN, 8, 0,
		                          0);
		checkOffscreenPopoverCase(view, identity, topSlot, scr, topEdge,
		                          8, 1, 1);
		checkOffscreenPopoverCase(view, identity, topSlot, scr, NAN, 8,
		                          1, 0);

		/* Offscreen mock mkd_popup_session cancel-replay & dup proof. */
		checkOffscreenCancelReplay(view, identity, view2, identity2,
		                           slot, slot2, pedge);
		fix.restored = 1;
	} @finally {
		popCap.active = 0;
		if (modWin)
			[modWin close];
		if (modWin2)
			[modWin2 close];
		if (modWin3)
			[modWin3 close];
		cleanupFixture(&fix);
		if (item2)
			[NSStatusBar.systemStatusBar removeStatusItem:item2];
		if (item)
			[NSStatusBar.systemStatusBar removeStatusItem:item];
	}
	puts("PASS: offscreen ModuleWindow placement/pinning, NSPopover "
	     "top/bottom edge flip & bounds, and cancel-replay/dup edge cases");
}

static void
testTrackingOnly(void)
{
	static const CGFloat ys[] = { 0.5, 55.5 };
	struct StatusFixture fix;
	NSStatusItem *item = nil;
	CustomStatusView *view = nil;
	NSWindow *native = nil;
	uint64_t identity = 0;
	NSString *layout;
	size_t iy;

	setupFixture(&fix, 1, 0);
	item = [NSStatusBar.systemStatusBar statusItemWithLength:30];
	item.visible = YES;
	view = [[CustomStatusView alloc] initWithFrame:NSMakeRect(0, 0, 30, 22)];
	view.trackRelease = YES;
	test_status_set_view(item, view);
	drain_all();
	native = view.window;
	require(native && native.windowNumber > 0,
	        "tracking fixture native window missing");
	@try {
		require(strncmp(invoke("set", fix.directory.UTF8String),
		                "ERROR", 5),
		        "tracking fixture set failed");
		require(native.windowNumber == -1 &&
		        strstr(invoke("verify", ""), "sourceContexts=0") !=
		            NULL &&
		        !countHostedPanelClasses(),
		        "tracking fixture did not stay windowless");
		identity = [itemState(item)[@"identity"] unsignedLongLongValue];
		require(identity > 0, "tracking fixture item identity missing");
		layout = [NSString stringWithFormat:@"%d 1000 800 56 1",
		                                    getpid()];
		invoke("remote-status-layout", layout.UTF8String);
		invoke("remote-layout",
		       slotPayload(identity, NSMakeRect(900, 800, 52, 56), YES,
		                   1, @"{52, 56}", NO)
		           .UTF8String);
		for (iy = 0; iy < TEST_LEN(ys); iy++) {
			NSString *down = [NSString
			    stringWithFormat:@"%llu 1 26 %.1f 1 0",
			                     identity, ys[iy]];
			NSString *up = [NSString
			    stringWithFormat:@"%llu 2 26 %.1f 1.1 0",
			                     identity, ys[iy]];

			view.currentEventMatches = NO;
			view.releaseInside = NO;
			CFRunLoopPerformBlock(
				CFRunLoopGetMain(), kCFRunLoopCommonModes, ^{
					require(!strncmp(invoke("remote-input",
					                        up.UTF8String),
					                 "PASS:", 5),
					        "tracking-loop release failed");
				});
			CFRunLoopWakeUp(CFRunLoopGetMain());
			require(!strncmp(invoke("remote-input",
			                        down.UTF8String),
			                 "PASS:", 5),
			        "tracking-loop press failed");
			require(view.currentEventMatches && view.releaseInside,
			        "currentEvent or tracking-loop release failed "
			        "at padding edge");
		}
	} @finally {
		cleanupFixture(&fix);
		if (item)
			[NSStatusBar.systemStatusBar removeStatusItem:item];
	}
	puts("PASS: windowless currentEvent and tracking-loop release "
	     "corrected at both padding edges");
	testBottomPopups();
}

/* --- Consolidated --banner mode (from status-banner.m) --- */

@interface MockBannerController : NSObject {
@public
	id statusItem;
}
@end
@implementation MockBannerController
@end

static NSDictionary *
bannerSlot(NSString *applet, NSString *scene, NSString *autosave, NSRect frame,
           CGFloat edge, CGFloat spacing)
{
	NSMutableDictionary *d = [@{
		@"frame": NSStringFromRect(frame),
		@"edge": @(edge),
		@"spacing": @(spacing)
	} mutableCopy];

	if (applet)
		d[@"applet"] = applet;
	if (scene)
		d[@"scene"] = scene;
	if (autosave)
		d[@"autosave"] = autosave;
	return d;
}

static unsigned long
parsePlacements(const char *st)
{
	const char *p = strstr(st, "bannerPlacements=");

	REQUIRE(p != NULL, "missing bannerPlacements");
	return strtoul(p + strlen("bannerPlacements="), NULL, 10);
}

static id
swiftInitWin(id self, SEL _cmd, NSRect rect)
{
	struct objc_super sup = { self, [NSWindow class] };

	(void)_cmd;
	return ((id (*)(struct objc_super *, SEL, NSRect, NSUInteger,
	                NSBackingStoreType, BOOL))objc_msgSendSuper)(
		&sup, @selector(initWithContentRect:styleMask:backing:defer:),
		rect, NSWindowStyleMaskBorderless, NSBackingStoreBuffered, YES);
}

static id
agentInitWin(id self, SEL _cmd, NSRect r, NSUInteger s, NSBackingStoreType b,
             BOOL df)
{
	struct objc_super sup = { self, [NSWindow class] };

	(void)_cmd;
	(void)df;
	return ((id (*)(struct objc_super *, SEL, NSRect, NSUInteger,
	                NSBackingStoreType, BOOL))objc_msgSendSuper)(
		&sup, @selector(initWithContentRect:styleMask:backing:defer:),
		r, s, b, YES);
}

static void
registerBannerClasses(void)
{
	Class a, c, m;
	NSUInteger sz = sizeof(id);

	if (!objc_getClass("MenuBarCore.DisplayItemAppKitWindow")) {
		a = objc_allocateClassPair(
			[NSWindow class], "MenuBarCore.DisplayItemAppKitWindow",
			0);
		REQUIRE(a != Nil, "alloc agent class failed");
		addOffscreenMethods(a, 0);
		class_addMethod(
			a,
			@selector(initWithContentRect:styleMask:backing:defer:),
			(IMP)agentInitWin,
			"@68@0:8{CGRect={CGPoint=dd}{CGSize=dd}}16Q48Q56B64");
		class_addMethod(
			a, @selector(initSwiftWithContentRect:),
			(IMP)swiftInitWin,
			"@48@0:8{CGRect={CGPoint=dd}{CGSize=dd}}16");
		objc_registerClassPair(a);
	}
	(void)[MockBannerController class];
	if (!objc_getClass("ControlCenterApp.SystemBannerWindow")) {
		c = objc_allocateClassPair(
			[NSPanel class], "ControlCenterApp.SystemBannerWindow",
			0);
		REQUIRE(c != Nil &&
		        class_addIvar(c, "controller", sz,
		                      (NSUInteger)log2(sz), "@"),
		        "register cc banner class failed");
		addOffscreenMethods(c, 1);
		objc_registerClassPair(c);
	}
	if (!objc_getClass("ControlCenterApp.ModuleWindow")) {
		m = objc_allocateClassPair(
			[NSPanel class], "ControlCenterApp.ModuleWindow", 0);
		REQUIRE(m != Nil, "register cc module window failed");
		addOffscreenMethods(m, 1);
		objc_registerClassPair(m);
	}
}

static void
makeInvisibleFixture(NSWindow *w)
{
	w.opaque = NO;
	w.backgroundColor = NSColor.clearColor;
	w.hasShadow = NO;
	w.ignoresMouseEvents = YES;
}

static NSWindow *
newModuleWin(NSMutableArray *wins, Class cls, NSRect slot, NSInteger level,
             NSView **subOut)
{
	NSWindow *w = [[cls alloc]
	    initWithContentRect:NSMakeRect(NSMinX(slot), NSMinY(slot) - 200,
	                                   200, 200)
	              styleMask:NSWindowStyleMaskBorderless
	                backing:NSBackingStoreBuffered
	                  defer:YES];
	NSView *sub = [[NSView alloc] initWithFrame:NSMakeRect(4, 4, 192, 106)];

	[wins addObject:w];
	makeInvisibleFixture(w);
	w.releasedWhenClosed = NO;
	if (level)
		w.level = level;
	[w.contentView addSubview:sub];
	if (subOut)
		*subOut = sub;
	return w;
}

static void
orderOutDuringPress(NSWindow *window, NSPoint point)
{
	Method mouse = class_getClassMethod(NSEvent.class,
	                                    @selector(mouseLocation));
	Method buttons = class_getClassMethod(NSEvent.class,
	                                      @selector(pressedMouseButtons));
	IMP position = imp_implementationWithBlock(^NSPoint(id obj) {
		(void)obj;
		return point;
	});
	IMP pressed = imp_implementationWithBlock(^NSUInteger(id obj) {
		(void)obj;
		return 1;
	});
	IMP oldMouse = method_setImplementation(mouse, position);
	IMP oldButtons = method_setImplementation(buttons, pressed);

	@try {
		[window orderOut:nil];
	} @finally {
		method_setImplementation(buttons, oldButtons);
		method_setImplementation(mouse, oldMouse);
		imp_removeBlock(pressed);
		imp_removeBlock(position);
	}
}

static NSWindow *
newAgentWin(NSMutableArray *all, NSRect r, NSInteger lvl, NSString *ident)
{
	NSWindow *w = ((id (*)(id, SEL, NSRect))objc_msgSend)(
		[objc_getClass("MenuBarCore.DisplayItemAppKitWindow") alloc],
		@selector(initSwiftWithContentRect:), r);

	REQUIRE(w != nil, "alloc agent window failed");
	makeInvisibleFixture(w);
	w.releasedWhenClosed = NO;
	w.level = lvl;
	w.collectionBehavior = 0x50;
	if (ident) {
		w.identifier = ident;
		w.accessibilityIdentifier = ident;
	}
	[all addObject:w];
	return w;
}

static void
setSlotsDirect(Call call, int pid, NSArray *slots)
{
	NSString *json = test_json_str(@{ @"pid": @(pid), @"slots": slots });

	REQUIRE(!strncmp(call("remote-banner-slots", json.UTF8String),
	                 "PASS:", 5),
	        "remote-banner-slots rejected");
}

static void
checkAnchor(NSWindow *w, NSRect slot, NSRect scr, CGFloat yEdge, int top,
            int vis, const char *msg)
{
	CGFloat bw = NSWidth(w.frame), bh = NSHeight(w.frame);
	CGFloat x = round(NSMidX(slot) - bw / 2.0);
	CGFloat y = top ? yEdge - 4.0 - bh : yEdge + 4.0;

	if (x + bw > NSMaxX(scr) - 4.0)
		x = NSMaxX(scr) - 4.0 - bw;
	REQUIRE(w.windowNumber == -1 && (!vis || w.isVisible) &&
	        fabs(w.frame.origin.x - x) < 1.0 &&
	        fabs(w.frame.origin.y - y) < 1.0,
	        msg);
}

static void
testBannerOnly(void)
{
	struct StatusFixture fix;
	Call call = NULL;
	CcVTimeFn setVTime = NULL;
	CcStepFn stepTimers = NULL;
	NSWindow *barPre, *bannerPre, *barNew, *volB, *brightB, *kbdB;
	NSPanel *legacyB;
	MockBannerController *ctrl;
	NSStatusItem *soundItem = nil, *bentoItem = nil;
	NSScreen *screen;
	NSRect scr, soundSlot, ccSlot, botSound;
	NSMutableArray *wins = [NSMutableArray array];
	CGFloat topEdge, botEdge, panelH = 48.0;
	unsigned long placements;
	uint64_t soundId = 0, bentoId = 0;
	const char *st;
	Method monitor = class_getClassMethod(
		NSEvent.class,
		@selector(addGlobalMonitorForEventsMatchingMask:handler:));
	IMP nativeMonitor = method_getImplementation(monitor);

	registerBannerClasses();
	screen = NSScreen.mainScreen ? NSScreen.mainScreen :
	                               NSScreen.screens.firstObject;
	REQUIRE(screen != nil, "no NSScreen");
	scr = screen.frame;
	topEdge = NSMaxY(scr) - panelH;
	botEdge = NSMinY(scr) + panelH;
	soundSlot = NSMakeRect(NSMaxX(scr) - 220, topEdge, 28, panelH);
	ccSlot = NSMakeRect(NSMaxX(scr) - 60, topEdge, 28, panelH);
	botSound = NSMakeRect(NSMaxX(scr) - 220, NSMinY(scr), 28, panelH);

	setupFixture(&fix, 1, 0);
	@try {
		call = (Call)dlsym(fix.library, "mkd_menubar_status_call");
		setVTime = (CcVTimeFn)dlsym(
			fix.library, "mkd_status_cc_set_virtual_time_for_test");
		stepTimers = (CcStepFn)dlsym(
			fix.library, "mkd_status_cc_step_timers_for_test");
		REQUIRE(call && setVTime && stepTimers,
		        "banner runtime test seams missing");

		localTrayMeta = nil;
		localBannerSlots = nil;
		localBannerSlotsAcked = NO;
		localDncBannerPosts = 0;

		st = call("verify", "");
		REQUIRE(strstr(st, "bannerHook=off,") &&
		        parsePlacements(st) == 0,
		        "bad initial banner state");

		barPre = newAgentWin(
			wins, NSMakeRect(NSMinX(scr) + 20, topEdge, 120, 24),
			24, @"menu-bar-window");
		bannerPre = newAgentWin(
			wins,
			NSMakeRect(NSMinX(scr) + 20, NSMinY(scr) + 20, 240, 64),
			101, @"volume-system-banner");
		[barPre orderFront:nil];
		[bannerPre orderFront:nil];
		REQUIRE(barPre.isVisible && barPre.windowNumber == -1 &&
		        bannerPre.isVisible && bannerPre.windowNumber == -1,
		        "pre offscreen windows failed");
		[barPre orderOut:nil];

		test_write_bar_json(fix.directory, @{
			@"location": @"top",
			@"thickness": @((int)panelH),
			@"integrated": @YES,
			@"customViews": @YES
		});
		REQUIRE(!strncmp(call("set", fix.directory.UTF8String),
		                 "PASS:", 5),
		        "set failed");
		REQUIRE(method_getImplementation(monitor) == nativeMonitor,
		        "tray intercepted app-owned NSEvent monitor");
		[barPre orderFront:nil];
		REQUIRE(!barPre.isVisible && barPre.windowNumber == -1,
		        "pre bar not suppressed after set");
		REQUIRE(bannerPre.isVisible && bannerPre.windowNumber == -1,
		        "pre banner retired");
		[bannerPre orderOut:nil];
		REQUIRE(!bannerPre.isVisible, "pre banner failed to dismiss");
		st = call("verify", "");
		REQUIRE(strstr(st, "bannerHook=on,") &&
		        parsePlacements(st) == 0,
		        "post-set banner state invalid");

		barNew = newAgentWin(
			wins, NSMakeRect(NSMinX(scr) + 40, topEdge, 140, 24),
			24, @"menu-bar-new");
		[barNew orderFront:nil];
		REQUIRE(!barNew.isVisible && barNew.windowNumber == -1,
		        "level-24 ordered on orderFront");
		[barNew orderFrontRegardless];
		REQUIRE(!barNew.isVisible && barNew.windowNumber == -1,
		        "level-24 ordered on orderFrontRegardless");
		[NSNotificationCenter.defaultCenter
		    postNotificationName:
		        NSApplicationDidChangeScreenParametersNotification
		                  object:NSApp];
		drain_all();
		REQUIRE(barNew.windowNumber == -1 &&
		        bannerPre.windowNumber == -1,
		        "screen reconfiguration mapped offscreen windows");
		[barNew setFrame:NSMakeRect(NSMinX(scr) + 40, topEdge, 160, 24)
		         display:NO];
		REQUIRE(barNew.windowNumber == -1,
		        "setFrame:display: mapped offscreen bar");
		[barNew setFrame:NSMakeRect(NSMinX(scr) + 40, topEdge, 180, 24)
		         display:NO
		         animate:NO];
		REQUIRE(barNew.windowNumber == -1 &&
		        bannerPre.windowNumber == -1,
		        "setFrame:display:animate: mapped offscreen window");

		/* Direct 0ms slot injection (zero distnoted waits). */
		setSlotsDirect(call, getpid() + 100000, @[
			bannerSlot(@"sound", @"com.apple.menuextra.sound", nil,
			           soundSlot, topEdge, 4),
			bannerSlot(@"controlcenter",
			           @"com.apple.menuextra.controlcenter", nil,
			           ccSlot, topEdge, 4)
		]);

		volB = newAgentWin(
			wins,
			NSMakeRect(NSMinX(scr) + 10, NSMinY(scr) + 10, 240, 64),
			101, @"volume-system-banner");
		[volB orderFront:nil];
		REQUIRE(volB.windowNumber == -1 && volB.level == 101 &&
		        volB.collectionBehavior == 0x50,
		        "volume banner props altered");
		checkAnchor(volB, soundSlot, scr, topEdge, 1, 1,
		            "volume banner not anchored below sound slot");
		REQUIRE(parsePlacements(call("verify", "")) == 1,
		        "volume count mismatch");
		[volB orderOut:nil];
		REQUIRE(!volB.isVisible, "volume banner failed dismiss");

		brightB = newAgentWin(
			wins, NSMakeRect(NSMinX(scr), NSMinY(scr), 240, 56),
			101, @"display-brightness-system-banner");
		kbdB = newAgentWin(
			wins, NSMakeRect(NSMinX(scr), NSMinY(scr), 220, 52),
			101, @"keyboard-brightness-system-banner");
		[brightB orderFront:nil];
		checkAnchor(brightB, ccSlot, scr, topEdge, 1, 1,
		            "display banner did not fall back");
		[kbdB orderFront:nil];
		checkAnchor(kbdB, ccSlot, scr, topEdge, 1, 1,
		            "keyboard banner did not fall back");
		[brightB orderOut:nil];
		[kbdB orderOut:nil];
		REQUIRE(parsePlacements(call("verify", "")) == 3,
		        "fallback placement count mismatch");

		[volB setFrame:NSMakeRect(NSMinX(scr) + 20, NSMinY(scr) + 20,
		                          260, 72)
		       display:NO];
		[volB orderFront:nil];
		checkAnchor(volB, soundSlot, scr, topEdge, 1, 1,
		            "updated volume banner did not re-anchor");
		REQUIRE(parsePlacements(call("verify", "")) == 4,
		        "setFrame + orderFront double counted");
		[volB orderOut:nil];

		/* Remaining slot updates use 0ms direct seam. */
		setSlotsDirect(call, getpid() + 100000, @[
			bannerSlot(@"sound", nil, nil, botSound, botEdge, 4)
		]);
		[volB setFrame:NSMakeRect(0, 0, 240, 64) display:NO];
		checkAnchor(volB, botSound, scr, botEdge, 0, 0,
		            "bottom banner not above slot");
		REQUIRE(parsePlacements(call("verify", "")) == 5,
		        "bottom placement count mismatch");

		{
			NSRect btSlot = NSMakeRect(NSMaxX(scr) - 300, topEdge,
			                           28, panelH);
			NSRect battSlot = NSMakeRect(NSMaxX(scr) - 360, topEdge,
			                             28, panelH);
			NSRect kbdInputSlot = NSMakeRect(NSMaxX(scr) - 420,
			                                 topEdge, 28, panelH);
			NSRect dispSlot = NSMakeRect(NSMaxX(scr) - 480, topEdge,
			                             28, panelH);
			NSRect kbdBrightSlot = NSMakeRect(NSMaxX(scr) - 540,
			                                  topEdge, 28, panelH);
			NSRect focusSlot = NSMakeRect(NSMaxX(scr) - 600,
			                              topEdge, 28, panelH);
			NSRect otherSlot = NSMakeRect(NSMinX(scr) + 20, topEdge,
			                              28, panelH);
			int pidA = getpid() + 100000;
			int pidB = getpid() + 100001;
			int pidC = getpid() + 100002;
			NSWindow *btB, *battB, *focB, *axB, *clearB;

			setSlotsDirect(call, pidA, @[
				bannerSlot(@"sound",
				           @"com.apple.menuextra.sound", nil,
				           soundSlot, topEdge, 4),
				bannerSlot(@"bluetooth",
				           @"com.apple.menuextra.bluetooth",
				           nil, btSlot, topEdge, 4),
				bannerSlot(@"battery",
				           @"com.apple.menuextra.battery", nil,
				           battSlot, topEdge, 4),
				bannerSlot(@"keyboard", nil, nil, kbdInputSlot,
				           topEdge, 4),
				bannerSlot(@"controlcenter",
				           @"com.apple.menuextra.controlcenter",
				           nil, ccSlot, topEdge, 4)
			]);
			setSlotsDirect(call, pidB, @[
				bannerSlot(nil, nil, @"Item-0", otherSlot,
				           topEdge, 4)
			]);
			setSlotsDirect(call, pidC, @[]);

			[volB setFrame:NSMakeRect(NSMinX(scr) + 10,
			                          NSMinY(scr) + 10, 240, 64)
			       display:NO];
			[volB orderFront:nil];
			checkAnchor(volB, soundSlot, scr, topEdge, 1, 1,
			            "pidB/pidC clobbered sound slot");
			[volB orderOut:nil];

			btB = newAgentWin(
				wins,
				NSMakeRect(NSMinX(scr), NSMinY(scr), 220, 64),
				101, @"accessory-system-banner-airpods");
			battB = newAgentWin(
				wins,
				NSMakeRect(NSMinX(scr), NSMinY(scr), 220, 64),
				101, @"low-battery-system-banner");
			[btB orderFront:nil];
			checkAnchor(btB, btSlot, scr, topEdge, 1, 1,
			            "accessory banner not below bluetooth");
			[battB orderFront:nil];
			checkAnchor(battB, battSlot, scr, topEdge, 1, 1,
			            "low-battery banner not below battery");
			[kbdB setFrame:NSMakeRect(NSMinX(scr), NSMinY(scr),
			                          220, 52)
			       display:NO];
			[kbdB orderFront:nil];
			checkAnchor(kbdB, ccSlot, scr, topEdge, 1, 1,
			            "keyboard-brightness hijacked by keyboard");
			[btB orderOut:nil];
			[battB orderOut:nil];
			[kbdB orderOut:nil];

			setSlotsDirect(call, pidA, @[
				bannerSlot(nil, @"com.apple.menuextra.display",
				           nil, dispSlot, topEdge, 4),
				bannerSlot(nil,
				           @"com.apple.menuextra."
				           "keyboard-brightness",
				           nil, kbdBrightSlot, topEdge, 4),
				bannerSlot(nil,
				           @"com.apple.menuextra.focusmode",
				           nil, focusSlot, topEdge, 4),
				bannerSlot(@"sound",
				           @"com.apple.menuextra.sound", nil,
				           soundSlot, topEdge, 4),
				bannerSlot(@"controlcenter",
				           @"com.apple.menuextra.controlcenter",
				           nil, ccSlot, topEdge, 4)
			]);

			[brightB setFrame:NSMakeRect(NSMinX(scr), NSMinY(scr),
			                             220, 56)
			          display:NO];
			[brightB orderFront:nil];
			checkAnchor(brightB, dispSlot, scr, topEdge, 1, 1,
			            "display banner not below display scene");
			[kbdB setFrame:NSMakeRect(NSMinX(scr), NSMinY(scr),
			                          220, 52)
			       display:NO];
			[kbdB orderFront:nil];
			checkAnchor(kbdB, kbdBrightSlot, scr, topEdge, 1, 1,
			            "keyboard-brightness banner not below "
			            "keyboard-brightness scene");
			focB = newAgentWin(
				wins,
				NSMakeRect(NSMinX(scr), NSMinY(scr), 220, 52),
				101, @"focus-system-banner");
			[focB orderFront:nil];
			checkAnchor(focB, focusSlot, scr, topEdge, 1, 1,
			            "focus banner not below focusmode scene");
			[brightB orderOut:nil];
			[kbdB orderOut:nil];
			[focB orderOut:nil];

			axB = newAgentWin(
				wins,
				NSMakeRect(NSMinX(scr) + 12, NSMinY(scr) + 12,
				           240, 64),
				0, nil);
			axB.identifier = @"_NS:42";
			axB.accessibilityIdentifier = @"volume-system-banner";
			[axB orderFront:nil];
			checkAnchor(axB, soundSlot, scr, topEdge, 1, 1,
			            "accessibilityIdentifier shadowed");
			[axB orderOut:nil];

			setSlotsDirect(call, pidB, @[]);
			[volB setFrame:NSMakeRect(NSMinX(scr) + 14,
			                          NSMinY(scr) + 14, 240, 64)
			       display:NO];
			[volB orderFront:nil];
			checkAnchor(volB, soundSlot, scr, topEdge, 1, 1,
			            "clearing pidB removed pidA slots");
			[volB orderOut:nil];

			{
				NSRect sSlot = NSMakeRect(NSMaxX(scr) - 246,
				                          topEdge, 30, panelH);
				NSRect bSlot = NSMakeRect(NSMaxX(scr) - 186,
				                          topEdge, 30, panelH);
				NSRect cSlot = NSMakeRect(NSMaxX(scr) - 124,
				                          topEdge, 22, panelH);
				NSRect sbSlot = NSMakeRect(
					NSMaxX(scr) - 246, NSMinY(scr), 30,
					panelH);
				NSWindow *vol367, *bat367, *cc367;
				CGFloat topY = topEdge - 8.0 + 9.5 - 151.0;
				CGFloat volX =
					round(NSMidX(sSlot) - 153.0) - 30.5;
				CGFloat batX =
					round(NSMidX(bSlot) - 153.0) - 30.5;
				CGFloat ccX =
					NSMaxX(scr) - 8.0 - 306.0 - 30.5;
				static const CGFloat hs[] = { 120, 151, 169,
					                      200, 260 };
				size_t hi;

				setSlotsDirect(call, pidA, @[
					bannerSlot(@"sound",
					           @"com.apple.menuextra.sound",
					           nil, sSlot, topEdge, 8),
					bannerSlot(
						@"battery",
						@"com.apple.menuextra.battery",
						nil, bSlot, topEdge, 8),
					bannerSlot(@"controlcenter",
					           @"com.apple.menuextra."
					           "controlcenter",
					           nil, cSlot, topEdge, 8)
				]);

				vol367 = newAgentWin(
					wins,
					NSMakeRect(NSMinX(scr), NSMinY(scr),
					           367, 151),
					101, @"volume-system-banner");
				bat367 = newAgentWin(
					wins,
					NSMakeRect(NSMinX(scr), NSMinY(scr),
					           367, 151),
					101, @"low-battery-system-banner");
				cc367 = newAgentWin(
					wins,
					NSMakeRect(NSMinX(scr), NSMinY(scr),
					           367, 151),
					101,
					@"display-brightness-system-banner");
				[vol367 orderFront:nil];
				[bat367 orderFront:nil];
				[cc367 orderFront:nil];
				REQUIRE(fabs(vol367.frame.origin.x - volX) <
				            0.6 &&
				        fabs(vol367.frame.origin.y - topY) <
				            0.6,
				        "367x151 sound banner margin mismatch");
				REQUIRE(fabs(bat367.frame.origin.x - batX) <
				            0.6 &&
				        fabs(bat367.frame.origin.y - topY) <
				            0.6,
				        "367x151 battery banner margin mismatch");
				REQUIRE(fabs(cc367.frame.origin.x - ccX) <
				            0.6 &&
				        fabs(cc367.frame.origin.y - topY) <
				            0.6,
				        "367x151 cc banner clamp mismatch");
				REQUIRE(vol367.frame.origin.x <
				            bat367.frame.origin.x &&
				        bat367.frame.origin.x <
				            cc367.frame.origin.x,
				        "367x151 battery collapsed onto cc");
				[vol367 orderOut:nil];
				[bat367 orderOut:nil];
				[cc367 orderOut:nil];

				placements = parsePlacements(call("verify", ""));
				[vol367 setFrame:NSMakeRect(NSMinX(scr) + 10,
				                            NSMinY(scr) + 10,
				                            367, 151)
				         display:NO];
				[vol367 orderFront:nil];
				REQUIRE(fabs(vol367.frame.origin.x - volX) <
				            0.6 &&
				        fabs(vol367.frame.origin.y - topY) <
				            0.6,
				        "367x151 updated sound margin mismatch");
				REQUIRE(parsePlacements(call("verify", "")) ==
				            placements + 1,
				        "367x151 setFrame+orderFront double");
				[vol367 orderOut:nil];

				/* Sweep 367x[120..260] top & bottom margins. */
				for (hi = 0; hi < TEST_LEN(hs); hi++) {
					CGFloat h = hs[hi];
					CGFloat wantTop =
						topEdge - 8.0 + 9.5 - h;

					setSlotsDirect(call, pidA, @[
						bannerSlot(
							@"sound",
							@"com.apple.menuextra."
							"sound",
							nil, sSlot, topEdge, 8)
					]);
					[vol367 setFrame:NSMakeRect(NSMinX(scr),
					                            NSMinY(scr),
					                            367, h)
					         display:NO];
					[vol367 orderFront:nil];
					REQUIRE(fabs(vol367.frame.origin.x -
					             volX) < 0.6 &&
					        fabs(vol367.frame.origin.y -
					             wantTop) < 0.6,
					        "367xH top banner margin");
					[vol367 orderOut:nil];

					setSlotsDirect(call, pidA, @[
						bannerSlot(
							@"sound",
							@"com.apple.menuextra."
							"sound",
							nil, sbSlot, botEdge,
							8)
					]);
					[vol367 setFrame:NSMakeRect(NSMinX(scr),
					                            NSMinY(scr),
					                            367, h)
					         display:NO];
					[vol367 orderFront:nil];
					REQUIRE(fabs(vol367.frame.origin.x -
					             volX) < 0.6 &&
					        fabs(vol367.frame.origin.y -
					             (botEdge + 8.0 - 75.5)) <
					            0.6,
					        "367xH bottom banner margin");
					[vol367 orderOut:nil];
				}
			}

			setSlotsDirect(call, pidA, @[]);
			placements = parsePlacements(call("verify", ""));
			clearB = newAgentWin(
				wins,
				NSMakeRect(NSMinX(scr) + 15, NSMinY(scr) + 15,
				           240, 64),
				101, @"volume-system-banner");
			[clearB orderFront:nil];
			REQUIRE(clearB.isVisible &&
			        fabs(clearB.frame.origin.x -
			             (NSMinX(scr) + 15)) < 1.0 &&
			        parsePlacements(call("verify", "")) ==
			            placements,
			        "clearing pidA did not remove pidA slots");
			[clearB orderOut:nil];
		}

		soundItem =
			[NSStatusBar.systemStatusBar statusItemWithLength:28];
		soundItem.button.title = @"Vol";
		objc_setAssociatedObject(soundItem.button,
		                         sel_registerName("mkdTrayApplet"),
		                         @"sound",
		                         OBJC_ASSOCIATION_RETAIN_NONATOMIC);
		soundItem.visible = YES;
		bentoItem =
			[NSStatusBar.systemStatusBar statusItemWithLength:28];
		bentoItem.autosaveName = @"BentoBox";
		bentoItem.button.title = @"CC";
		bentoItem.visible = YES;

		localTrayMeta = nil;
		call("remote-status-layout",
		     [NSString stringWithFormat:@"%d %.0f %.0f %.0f 1",
		                                getpid(), NSMaxX(scr) - 20,
		                                topEdge, panelH]
		         .UTF8String);
		REQUIRE(test_pump_runloop_until(^BOOL {
			        return localTrayMeta.count == 2;
		        },
		                                3.0),
		        "local tray surfaces timeout");
		for (NSDictionary *m in localTrayMeta) {
			if ([m[@"applet"] isEqual:@"sound"])
				soundId =
					[m[@"window"] unsignedLongLongValue];
			else
				bentoId =
					[m[@"window"] unsignedLongLongValue];
		}
		REQUIRE(soundId && bentoId, "missing item ids");

		localBannerSlotsAcked = NO;
		localBannerSlots = nil;
		call("remote-layout",
		     test_json_str(@[
			     layoutSlotDict(soundId, botSound, NO, NSMinY(scr),
			                    1, 8, nil),
			     layoutSlotDict(bentoId, NSZeroRect, NO, 0, 0, -1,
			                    nil)
		     ])
		         .UTF8String);
		REQUIRE(localBannerSlotsAcked && localBannerSlots.count == 1,
		        "hidden fullscreen banner slot not published");
		REQUIRE(fabs([localBannerSlots.firstObject[@"edge"]
		                 doubleValue] -
		             NSMinY(scr)) < 0.6,
		        "hidden fullscreen banner slot edge mismatch");

		localBannerSlotsAcked = NO;
		localBannerSlots = nil;
		call("remote-layout",
		     test_json_str(@[
			     layoutSlotDict(soundId, soundSlot, YES, topEdge, 1,
			                    4, nil),
			     layoutSlotDict(bentoId, ccSlot, YES, topEdge, 1, 4,
			                    nil)
		     ])
		         .UTF8String);
		REQUIRE(localBannerSlotsAcked && localBannerSlots.count == 2,
		        "local slots in-process publish failed");
		REQUIRE(localDncBannerPosts == 0,
		        "banner slots unexpectedly posted to DNC");

		ctrl = [MockBannerController new];
		ctrl->statusItem = soundItem;
		legacyB = [[objc_getClass("ControlCenterApp.SystemBannerWindow")
		    alloc]
		    initWithContentRect:NSMakeRect(NSMinX(scr), NSMinY(scr),
		                                   200, 50)
		              styleMask:NSWindowStyleMaskBorderless
		                backing:NSBackingStoreBuffered
		                  defer:YES];
		[wins addObject:legacyB];
		makeInvisibleFixture(legacyB);
		legacyB.releasedWhenClosed = NO;
		legacyB.level = 0;
		legacyB.collectionBehavior = 0;
		object_setIvar(
			legacyB,
			class_getInstanceVariable([legacyB class], "controller"),
			ctrl);
		placements = parsePlacements(call("verify", ""));
		[legacyB setFrame:NSMakeRect(10, 10, 200, 50)
		          display:NO
		          animate:NO];
		[legacyB orderFront:nil];
		checkAnchor(legacyB, soundSlot, scr, topEdge, 1, 1,
		            "legacy SystemBannerWindow did not anchor");
		REQUIRE(legacyB.level == 101 &&
		        (legacyB.collectionBehavior & 2) == 2,
		        "legacy visibility not enforced");
		REQUIRE(parsePlacements(call("verify", "")) == placements + 1,
		        "legacy animate+orderFront double counted");

		/* Deterministic 0ms ModuleWindow FSM with virtual timers. */
		setVTime(1);
		{
			Class modCls =
				objc_getClass("ControlCenterApp.ModuleWindow");
			NSWindow *modW, *next, *holdExp;
			NSView *sub;
			NSRect settledFrame;
			NSString *bentoArg =
				[NSString stringWithFormat:@"%llu", bentoId];
			NSString *soundArg =
				[NSString stringWithFormat:@"%llu", soundId];

			/* 50ms hold-timer expiry path on unsettled window. */
			call("remote-ax", bentoArg.UTF8String);
			holdExp = newModuleWin(wins, modCls, ccSlot,
			                       NSStatusWindowLevel, NULL);
			[holdExp orderFront:nil];
			REQUIRE(holdExp.windowNumber == -1 &&
			        holdExp.alphaValue == 0.0,
			        "hold-expiry ModuleWindow not held invisible");
			REQUIRE(stepTimers(49) == 0 && holdExp.alphaValue == 0.0,
			        "hold timer fired before 50ms");
			REQUIRE(stepTimers(1) == 1 && holdExp.alphaValue >= 0.99,
			        "hold timer did not reveal at 50ms");
			[holdExp orderOut:nil];
			REQUIRE(!holdExp.visible,
			        "hold-expiry ModuleWindow did not dismiss");

			/* Settled reveal + switch + timeout FSM. */
			call("remote-ax", bentoArg.UTF8String);
			modW = newModuleWin(wins, modCls, ccSlot,
			                    NSStatusWindowLevel, &sub);
			[modW orderFront:nil];
			REQUIRE(modW.windowNumber == -1 &&
			        modW.alphaValue == 0.0,
			        "unsettled ModuleWindow was not held invisible");
			sub.frame = NSMakeRect(4, 4, 192, 192);
			drain_all();
			REQUIRE(modW.alphaValue == 1.0 &&
			        fabs(NSMaxY(modW.frame) -
			             (topEdge - 4.0 + 4.0)) <= 1.0 &&
			        fabs(NSMaxX(modW.frame) - NSMaxX(scr)) <= 1.0,
			        "settled ModuleWindow wrong alpha or anchor");
			settledFrame = modW.frame;
			[sub setHidden:YES];
			[modW setFrameTopLeftPoint:NSMakePoint(10, 10)];
			REQUIRE(NSEqualRects(modW.frame, settledFrame),
			        "closing unsettled ModuleWindow jumped");
			[sub setHidden:NO];
			orderOutDuringPress(
				modW,
				NSMakePoint(NSMidX(soundSlot),
				            NSMidY(soundSlot)));
			REQUIRE(modW.visible,
			        "native monitor closed module before press");
			call("remote-ax", soundArg.UTF8String);
			[modW orderOut:nil];
			REQUIRE(modW.visible,
			        "tray switch hid old module before replacement");
			next = newModuleWin(wins, modW.class, soundSlot, 0,
			                    &sub);
			[next orderFront:nil];
			REQUIRE(next.windowNumber == -1 && modW.visible &&
			        next.alphaValue == 0,
			        "unsettled module released its predecessor");
			sub.frame = NSMakeRect(4, 4, 192, 192);
			drain_all();
			REQUIRE(next.visible && next.alphaValue >= 0.99 &&
			        !modW.visible &&
			        fabs(NSMaxX(next.frame) - NSMaxX(scr)) <= 1.0,
			        "settled module did not replace old module");
			call("remote-ax", bentoArg.UTF8String);
			[next close];
			REQUIRE(next.visible,
			        "native close bypassed the tray switch");
			[modW orderFront:nil];
			REQUIRE(!next.visible && modW.visible &&
			        modW.alphaValue >= 0.99,
			        "settled module did not release deferred close");
			orderOutDuringPress(
				modW,
				NSMakePoint(NSMidX(ccSlot), NSMidY(ccSlot)));
			REQUIRE(!modW.visible,
			        "same-item dismissal was deferred");
			call("remote-ax", bentoArg.UTF8String);
			[modW orderFront:nil];
			orderOutDuringPress(
				modW, NSMakePoint(NSMidX(scr), NSMidY(scr)));
			REQUIRE(!modW.visible,
			        "outside dismissal was deferred");
			call("remote-ax", bentoArg.UTF8String);
			[modW orderFront:nil];
			orderOutDuringPress(
				modW,
				NSMakePoint(NSMinX(soundSlot) - 16,
				            NSMidY(soundSlot)));
			REQUIRE(modW.visible,
			        "foreign tray press lost its predecessor");
			call("remote-popup-close", "");
			REQUIRE(!modW.visible,
			        "panel acknowledgement left old module visible");

			/* 150ms switch timeout driven deterministically. */
			call("remote-ax", bentoArg.UTF8String);
			[modW orderFront:nil];
			call("remote-ax", soundArg.UTF8String);
			[modW orderOut:nil];
			REQUIRE(modW.visible && stepTimers(149) == 0 &&
			        modW.visible,
			        "switch timer fired before 150ms");
			REQUIRE(stepTimers(1) == 1 && !modW.visible,
			        "failed tray switch did not release at 150ms");

			[next orderFront:nil];
			call("remote-ax", bentoArg.UTF8String);
			[next orderOut:nil];
			[next orderFront:nil];
			REQUIRE(next.visible && next.alphaValue >= 0.99,
			        "reused window disappeared during tray switch");
			call("remote-ax", soundArg.UTF8String);
			[next close];
			REQUIRE(next.visible,
			        "reused module lost the next switch");

			/* Verify _NSGlobalEventObserver outside-press guard
			 * suppresses matching panel clicks and restores on
			 * uninstall. */
			{
				__block int gmonHits = 0;
				id gmon = [NSEvent
				    addGlobalMonitorForEventsMatchingMask:
				        (NSEventMaskLeftMouseDown |
				         NSEventMaskLeftMouseUp)
				                                  handler:^(
				                                      NSEvent *e) {
					                                  (void)e;
					                                  gmonHits++;
				                                  }];
				Ivar blkIv = gmon ? class_getInstanceVariable(
							    object_getClass(
								    gmon),
							    "_block") :
						    NULL;
				REQUIRE(gmon && blkIv,
				        "global monitor _block ivar missing");
				@try {
					void (^blk)(id);
					NSString *clickDown = [NSString
						stringWithFormat:
							@"%llu 1 10 20 123.45 "
							@"0",
							soundId];
					NSEvent *dnEv = [NSEvent
					    mouseEventWithType:
					        NSEventTypeLeftMouseDown
					              location:NSMakePoint(
					                           10, 10)
					         modifierFlags:0
					             timestamp:123.45
					          windowNumber:0
					               context:nil
					           eventNumber:1
					            clickCount:1
					              pressure:1.0];
					NSEvent *upEv = [NSEvent
					    mouseEventWithType:
					        NSEventTypeLeftMouseUp
					              location:NSMakePoint(
					                           10, 10)
					         modifierFlags:0
					             timestamp:123.45
					          windowNumber:0
					               context:nil
					           eventNumber:2
					            clickCount:1
					              pressure:0.0];

					call("remote-input",
					     clickDown.UTF8String);
					blk = (void (^)(id))object_getIvar(
						gmon, blkIv);
					REQUIRE(blk != nil,
					        "wrapped monitor block nil");
					blk(dnEv);
					REQUIRE(gmonHits == 0,
					        "matching tray click was not "
					        "suppressed by gmon");
					blk(upEv);
					REQUIRE(gmonHits == 1,
					        "mouse-up should not be "
					        "suppressed by gmon");
					setVTime(0);
					REQUIRE(!strncmp(call("restore", ""),
					                 "PASS:", 5),
					        "restore failed");
					fix.restored = 1;
					blk = (void (^)(id))object_getIvar(
						gmon, blkIv);
					REQUIRE(blk != nil,
					        "restored monitor block nil");
					blk(dnEv);
					REQUIRE(gmonHits == 2,
					        "restore did not unwrap "
					        "global monitor");
				} @finally {
					[NSEvent removeMonitor:gmon];
				}
			}
			REQUIRE(!next.visible,
			        "restore leaked a pending module close");
		}

		REQUIRE(legacyB.level == 0 && legacyB.collectionBehavior == 0,
		        "restore did not revert legacy props");
		[legacyB orderOut:nil];
		[barNew orderFront:nil];
		REQUIRE(barNew.isVisible, "restore did not unhook agent");
		[barNew orderOut:nil];
		st = call("verify", "");
		REQUIRE(strstr(st, "bannerHook=off,") &&
		        strstr(st, "observers=0,"),
		        "post-restore leak");
	} @finally {
		if (setVTime)
			setVTime(0);
		if (!fix.restored && call) {
			call("restore", "");
			fix.restored = 1;
		}
		for (NSWindow *w in wins)
			[w orderOut:nil];
		if (soundItem)
			[NSStatusBar.systemStatusBar
			    removeStatusItem:soundItem];
		if (bentoItem)
			[NSStatusBar.systemStatusBar
			    removeStatusItem:bentoItem];
		cleanupFixture(&fix);
	}
	puts("PASS: system banner visibility, placement, fallback, "
	     "deterministic ModuleWindow FSM and restore verified");
}

/* --- Consolidated --ax-input mode (from status-accessibility-runtime.m) --- */

@interface ControlHost : NSWindow
@end
@implementation ControlHost
- (BOOL)isVisible { return YES; }
- (BOOL)isOnActiveSpace { return YES; }
@end

@interface ControlGroup : NSView
@property(nonatomic, copy) NSArray *controls;
@property(nonatomic) unsigned first, second;
@property(nonatomic) unsigned labelReads;
@end
@implementation ControlGroup
- (NSString *)accessibilityLabel
{
	++_labelReads;
	return @"Controls";
}
- (NSArray *)accessibilityChildren { return self.controls; }
- (void)press:(NSButton *)sender
{
	REQUIRE(NSApp.currentEvent.type == NSEventTypeLeftMouseDown,
	        "control press missing currentEvent");
	if (sender.tag)
		++_second;
	else
		++_first;
}
@end

@interface CountingButton : NSButton
@property(nonatomic) unsigned labelReads, enabledReads;
@end
@implementation CountingButton
- (NSString *)accessibilityLabel
{
	++_labelReads;
	return nil;
}
- (BOOL)isEnabled
{
	++_enabledReads;
	return [super isEnabled];
}
@end

@interface AdjustableControl : NSAccessibilityElement
@property(nonatomic) NSInteger value;
@property(nonatomic) BOOL disabled;
@end
@implementation AdjustableControl
- (NSString *)accessibilityRole { return NSAccessibilitySliderRole; }
- (NSString *)accessibilityLabel { return @"Level"; }
- (id)accessibilityValue { return @(self.value); }
- (NSRect)accessibilityFrame { return NSMakeRect(0, 0, 80, 22); }
- (BOOL)isAccessibilityEnabled { return !self.disabled; }
- (BOOL)accessibilityPerformIncrement
{
	REQUIRE(NSApp.currentEvent.type == NSEventTypeLeftMouseDown,
	        "increment missing currentEvent");
	++self.value;
	return YES;
}
- (BOOL)accessibilityPerformDecrement
{
	REQUIRE(NSApp.currentEvent.type == NSEventTypeLeftMouseDown,
	        "decrement missing currentEvent");
	--self.value;
	return YES;
}
@end

@interface ExtendedInputView : NSView
@property unsigned moved, dragged, rightDown, rightUp, rightDragged;
@property unsigned otherDown, otherUp, otherDragged;
@property unsigned scrolls, keyDowns, keyUps, flagsChanges;
@property NSInteger lastClicks, lastButton;
@property NSEventModifierFlags lastFlags;
@property double lastDeltaX, lastDeltaY;
@property unsigned short lastKeyCode;
@property(copy) NSString *lastChars;
@end

@implementation ExtendedInputView
- (void)mouseMoved:(NSEvent *)e
{
	self.moved++;
	self.lastFlags = e.modifierFlags;
}
- (void)mouseDragged:(NSEvent *)e
{
	self.dragged++;
	self.lastFlags = e.modifierFlags;
}
- (void)rightMouseDown:(NSEvent *)e
{
	self.rightDown++;
	self.lastClicks = e.clickCount;
	self.lastFlags = e.modifierFlags;
}
- (void)rightMouseUp:(NSEvent *)e { (void)e; self.rightUp++; }
- (void)rightMouseDragged:(NSEvent *)e { (void)e; self.rightDragged++; }
- (void)otherMouseDown:(NSEvent *)e
{
	self.otherDown++;
	self.lastButton = e.buttonNumber;
	self.lastClicks = e.clickCount;
	self.lastFlags = e.modifierFlags;
}
- (void)otherMouseUp:(NSEvent *)e { (void)e; self.otherUp++; }
- (void)otherMouseDragged:(NSEvent *)e { (void)e; self.otherDragged++; }
- (void)scrollWheel:(NSEvent *)e
{
	self.scrolls++;
	self.lastDeltaY = e.deltaY;
	self.lastDeltaX = e.deltaX;
}
- (void)keyDown:(NSEvent *)e
{
	self.keyDowns++;
	self.lastKeyCode = e.keyCode;
	self.lastChars = e.characters;
	self.lastFlags = e.modifierFlags;
}
- (void)keyUp:(NSEvent *)e
{
	self.keyUps++;
	self.lastKeyCode = e.keyCode;
}
- (void)flagsChanged:(NSEvent *)e
{
	self.flagsChanges++;
	self.lastKeyCode = e.keyCode;
	self.lastFlags = e.modifierFlags;
}
@end

@interface MultiMenuControl : NSView
@property unsigned shown;
@end
@implementation MultiMenuControl
- (NSAccessibilityRole)accessibilityRole
{
	return NSAccessibilityMenuButtonRole;
}
- (NSString *)accessibilityLabel { return @"MenuControl"; }
- (BOOL)isAccessibilityElement { return YES; }
- (BOOL)accessibilityPerformShowMenu { self.shown++; return YES; }
@end

@interface MultiControlContainer : NSView
@property unsigned aCount, bCount;
@property(strong) MultiMenuControl *menuControl;
@end
@implementation MultiControlContainer
- (instancetype)initWithFrame:(NSRect)frame
{
	NSButton *a, *b;

	if ((self = [super initWithFrame:frame])) {
		a = [NSButton buttonWithTitle:@"Alpha"
		                       target:self
		                       action:@selector(hitA:)];
		a.frame = NSMakeRect(0, 0, 30, 22);
		b = [NSButton buttonWithTitle:@"Beta"
		                       target:self
		                       action:@selector(hitB:)];
		b.buttonType = NSButtonTypeSwitch;
		b.frame = NSMakeRect(30, 0, 30, 22);
		_menuControl = [[MultiMenuControl alloc]
		    initWithFrame:NSMakeRect(60, 0, 30, 22)];
		[self addSubview:a];
		[self addSubview:b];
		[self addSubview:_menuControl];
	}
	return self;
}
- (void)hitA:(id)sender { (void)sender; self.aCount++; }
- (void)hitB:(id)sender { (void)sender; self.bCount++; }
@end

static unsigned
statusWindowSources(void)
{
	NSArray *windows = CFBridgingRelease(CGWindowListCopyWindowInfo(
		kCGWindowListOptionAll, kCGNullWindowID));
	unsigned count = 0;

	for (NSDictionary *w in windows)
		if ([w[(id)kCGWindowOwnerPID] intValue] == getpid() &&
		    [w[(id)kCGWindowLayer] intValue] == 25)
			++count;
	return count;
}

static void
checkAxButton(NSDictionary *(*metadata)(NSView *, int), ControlGroup *group)
{
	CountingButton *button = [CountingButton new];
	NSDictionary *description;

	button.target = group;
	button.action = @selector(press:);
	button.title = @"Start";
	button.labelReads = button.enabledReads = 0;
	description = metadata(button, 0);
	REQUIRE([description[@"axLabel"] isEqual:@"Start"] &&
	        [description[@"axEnabled"] boolValue],
	        "ax button start metadata mismatch");
	REQUIRE(button.labelReads == 1 && button.enabledReads == 1,
	        "ax button read counts mismatch");
	button.title = @"Stop";
	button.enabled = NO;
	description = metadata(button, 0);
	REQUIRE([description[@"axLabel"] isEqual:@"Stop"] &&
	        ![description[@"axEnabled"] boolValue],
	        "ax button stop metadata mismatch");
}

static void
sendExtPackets(Call callFn, uint64_t itemId, NSArray<NSString *> *packets,
               unsigned long optcmd)
{
	for (NSString *pkt in packets) {
		NSString *msg = [NSString
		    stringWithFormat:@"%llu %@", (unsigned long long)itemId,
		                     [pkt stringByReplacingOccurrencesOfString:
		                              @"{M}"
		                                                    withString:
		                                                        [NSString
		                                                            stringWithFormat:
		                                                                @"%lu",
		                                                                optcmd]]];
		const char *reply = callFn("remote-input", msg.UTF8String);

		REQUIRE(reply && !strncmp(reply, "PASS:", 5),
		        "extended remote-input failed");
	}
}

static void
checkExtendedInput(const char *dir, Call callFn,
                   NSDictionary *(*stateFn)(NSStatusItem *),
                   NSDictionary *(*axFn)(NSView *, int))
{
	NSStatusItem *evitem, *multiitem;
	ExtendedInputView *evview;
	MultiControlContainer *multiview;
	NSDictionary *evrec, *multirec, *axdesc;
	uint64_t evid, multiid;
	NSArray *controls, *malformed;
	NSString *layout, *msg;
	const char *reply;
	unsigned long optcmd =
		NSEventModifierFlagOption | NSEventModifierFlagCommand;

	reply = callFn("set", dir);
	REQUIRE(reply && !strncmp(reply, "PASS:", 5), "ext set 1 failed");
	evitem = [NSStatusBar.systemStatusBar statusItemWithLength:40];
	evview = [[ExtendedInputView alloc]
	    initWithFrame:NSMakeRect(0, 0, 40, 22)];
	multiitem = [NSStatusBar.systemStatusBar statusItemWithLength:90];
	multiview = [[MultiControlContainer alloc]
	    initWithFrame:NSMakeRect(0, 0, 90, 22)];
	test_status_set_view(evitem, evview);
	test_status_set_view(multiitem, multiview);
	reply = callFn("set", dir);
	REQUIRE(reply && !strncmp(reply, "PASS:", 5), "ext set 2 failed");
	evrec = stateFn(evitem);
	multirec = stateFn(multiitem);
	REQUIRE(evrec && multirec, "ext state missing");
	evid = [evrec[@"identity"] unsignedLongLongValue];
	multiid = [multirec[@"identity"] unsignedLongLongValue];
	REQUIRE(evid && multiid, "ext identities missing");
	axdesc = axFn(multiview, 0);
	controls = axdesc[@"axControls"];
	REQUIRE(controls.count == 3, "multiview axControls count mismatch");
	reply = callFn("remote-status-layout",
	               [NSString stringWithFormat:@"%d 1000 800 48 1", getpid()]
	                   .UTF8String);
	REQUIRE(reply && !strncmp(reply, "PASS:", 5),
	        "ext remote-status-layout failed");
	layout = test_json_str(@[
		@{
			@"window": @(evid),
			@"frame": @"{{200, 800}, {40, 48}}",
			@"cell": @"{40, 48}",
			@"visible": @YES,
			@"scale": @2
		},
		@{
			@"window": @(multiid),
			@"frame": @"{{260, 800}, {90, 48}}",
			@"cell": @"{90, 48}",
			@"visible": @YES,
			@"scale": @2
		}
	]);
	reply = callFn("remote-layout", layout.UTF8String);
	REQUIRE(reply && !strncmp(reply, "PASS:", 5),
	        "ext remote-layout failed");

	/* Malformed remote-input parser fuzz/boundary table. */
	malformed = @[
		@"", @"   ", @"5x 20 24 1 0", @"5 nan 24 1 0",
		@"5 20 inf 1 0", @"5 20 24 -inf 0", @"5 20 24 -0.1 0",
		@"23 20 24 1 0", @"0 20 24 1 0", @"-1 20 24 1 0",
		@"999 20 24 1 0", @"10 20 24 1 0 0 1 0 0 49 zz",
		@"10 20 24 1 0 0 1 0 0 49 7",
		[@"10 20 24 1 0 0 1 0 0 49 "
		    stringByAppendingString:
		        [@"" stringByPaddingToLength:130
		                          withString:@"41"
		                     startingAtIndex:0]],
		@"10 20 24 1 0 0 1 0 0 65536 -",
		@"10 20 24 1 0 0 -1 0 0 49 -",
		@"5 20 24 1", @"5 20 24 1 0 "
	];
	for (NSString *packet in malformed) {
		msg = [NSString stringWithFormat:@"%llu %@",
		                                 (unsigned long long)evid,
		                                 packet];
		reply = callFn("remote-input", msg.UTF8String);
		REQUIRE(reply && !strncmp(reply, "ERROR:", 6),
		        "malformed remote-input was not rejected");
	}
	REQUIRE(!evview.moved && !evview.keyDowns && !evview.scrolls,
	        "malformed remote-input triggered view events");

	sendExtPackets(callFn, evid, @[
		@"5 20.0 24.0 1.0 0.0 0.0 1 0 {M} 0 -",
		@"6 22.0 24.0 1.1 0.0 0.0 1 0 {M} 0 -",
		@"3 20.0 24.0 1.2 0.0 0.0 2 1 {M} 0 -",
		@"7 21.0 24.0 1.25 0.0 0.0 1 1 {M} 0 -",
		@"4 21.0 24.0 1.3 0.0 0.0 2 1 {M} 0 -",
		@"25 20.0 24.0 1.4 0.0 0.0 1 2 {M} 0 -",
		@"27 21.0 24.0 1.45 0.0 0.0 1 2 {M} 0 -",
		@"26 21.0 24.0 1.5 0.0 0.0 1 2 {M} 0 -",
		@"22 20.0 24.0 1.6 3.500 -2.250 1 0 0 0 -",
		@"10 20.0 24.0 1.7 0.0 0.0 1 0 {M} 12 71",
		@"11 20.0 24.0 1.75 0.0 0.0 1 0 {M} 12 71",
		@"12 20.0 24.0 1.8 0.0 0.0 1 0 {M} 55 -"
	],
	               optcmd);
	REQUIRE(evview.moved == 1 && evview.dragged == 1,
	        "moved/dragged count mismatch");
	REQUIRE(evview.rightDown == 1 && evview.rightUp == 1 &&
	        evview.rightDragged == 1,
	        "right mouse counts mismatch");
	REQUIRE(evview.otherDown == 1 && evview.otherUp == 1 &&
	        evview.otherDragged == 1 && evview.lastClicks == 1,
	        "other mouse counts mismatch");
	REQUIRE(evview.scrolls == 1 && evview.lastDeltaY > 3.0 &&
	        evview.lastDeltaX < -2.0,
	        "scroll delta mismatch");
	REQUIRE(evview.keyDowns == 1 && evview.keyUps == 1 &&
	        [evview.lastChars isEqual:@"q"],
	        "key event mismatch");
	REQUIRE(evview.flagsChanges == 1 && evview.lastKeyCode == 55 &&
	        (evview.lastFlags & optcmd) == optcmd,
	        "flagsChanged mismatch");

	for (NSDictionary *ctrl in controls) {
		NSString *cmd = [NSString
		    stringWithFormat:@"%llu %@", (unsigned long long)multiid,
		                     ctrl[@"id"]];
		reply = callFn("remote-ax", cmd.UTF8String);
		REQUIRE(reply && !strncmp(reply, "PASS:", 5),
		        "multiview remote-ax failed");
	}
	REQUIRE(multiview.aCount == 1 && multiview.bCount == 1 &&
	        multiview.menuControl.shown == 1,
	        "multiview remote-ax counts mismatch");

	sendExtPackets(callFn, multiid, @[
		@"10 10.0 24.0 2.0 0.0 0.0 1 0 0 48 09",
		@"10 10.0 24.0 2.1 0.0 0.0 1 0 0 49 20",
		@"10 10.0 24.0 2.2 0.0 0.0 1 0 0 48 09",
		@"10 10.0 24.0 2.3 0.0 0.0 1 0 0 36 0d",
		@"10 10.0 24.0 2.4 0.0 0.0 1 0 0 124 -",
		@"10 10.0 24.0 2.5 0.0 0.0 1 0 0 49 20"
	],
	               0);
	REQUIRE(multiview.aCount == 2 && multiview.bCount == 2 &&
	        multiview.menuControl.shown == 2,
	        "keyboard nav counts mismatch");

	[(NSButton *)multiview.subviews[1] setEnabled:NO];
	sendExtPackets(callFn, multiid, @[
		@"10 10.0 24.0 2.6 0.0 0.0 1 0 {M} 48 09",
		@"10 10.0 24.0 2.7 0.0 0.0 1 0 0 49 20",
		@"10 10.0 24.0 2.8 0.0 0.0 1 0 0 123 -",
		@"10 10.0 24.0 2.9 0.0 0.0 1 0 0 36 0d"
	],
	               NSEventModifierFlagShift);
	REQUIRE(multiview.aCount == 3 && multiview.bCount == 2 &&
	        multiview.menuControl.shown == 3,
	        "disabled control skip nav mismatch");

	reply = callFn("restore", "");
	REQUIRE(reply && !strncmp(reply, "PASS:", 5), "ext restore failed");
	[NSStatusBar.systemStatusBar removeStatusItem:evitem];
	[NSStatusBar.systemStatusBar removeStatusItem:multiitem];
}

static void
testAxInputOnly(void)
{
	struct StatusFixture fix;
	Call call = NULL;
	NSDictionary *(*state)(NSStatusItem *);
	NSDictionary *(*metadata)(NSView *, int);
	TrayAxClassFn axViewClassFn;
	TrayAxMetaFn axMetaFn;
	ControlGroup *group;
	NSStatusItem *item = nil;
	NSButton *first, *second;
	AdjustableControl *adjustable;
	NSWindow *native, *host = nil;
	NSView *parent;
	NSDictionary *record, *description;
	NSString *identity, *stale;
	NSEvent *previous;

	setupFixture(&fix, 1, 0);
	test_write_bar_json(fix.directory, @{
		@"location": @"top",
		@"thickness": @48,
		@"integrated": @YES,
		@"customViews": @YES,
		@"text": @"#e6e7e8"
	});
	@try {
		call = (Call)dlsym(fix.library, "mkd_menubar_status_call");
		state = dlsym(fix.library, "mkd_status_lifecycle_state");
		metadata = dlsym(fix.library, "mkd_status_accessibility");
		REQUIRE(call && state && metadata, "ax runtime symbols missing");

		group = [[ControlGroup alloc]
		    initWithFrame:NSMakeRect(0, 0, 80, 22)];
		checkAxButton(metadata, group);
		first = [[NSButton alloc]
		    initWithFrame:NSMakeRect(0, 0, 40, 22)];
		second = [[NSButton alloc]
		    initWithFrame:NSMakeRect(40, 0, 40, 22)];
		first.title = @"First";
		second.title = @"Second";
		first.tag = 0;
		second.tag = 1;
		group.controls = @[first, second];
		for (NSButton *button in group.controls) {
			button.target = group;
			button.action = @selector(press:);
			[group addSubview:button];
		}
		item = [NSStatusBar.systemStatusBar statusItemWithLength:80];
		test_status_set_view(item, group);
		native = group.window;
		parent = group.superview;
		REQUIRE(native && parent, "ax fixture native window missing");
		@autoreleasepool {
			REQUIRE(!strncmp(call("set", fix.directory.UTF8String),
			                 "PASS:", 5),
			        "ax set failed");
		}
		record = state(item);
		REQUIRE(record && native.windowNumber == -1 && !group.window,
		        "ax item not retired");
		identity = [record[@"identity"] stringValue];
		REQUIRE(!strncmp(call("remote-status-layout",
		                      [NSString
		                          stringWithFormat:@"%d 1000 800 48 1",
		                                           getpid()]
		                          .UTF8String),
		                 "PASS:", 5),
		        "ax remote-status-layout failed");
		REQUIRE(!strncmp(call("remote-layout",
		                      test_json_str(@[@{
			                      @"window": record[@"identity"],
			                      @"visible": @YES,
			                      @"frame": NSStringFromRect(
				                      NSMakeRect(200, 500, 100,
				                                 48)),
			                      @"cell": NSStringFromSize(
				                      NSMakeSize(100, 48)),
			                      @"scale": @1
		                      }])
		                          .UTF8String),
		                 "PASS:", 5),
		        "ax remote-layout failed");
		drain_all();
		REQUIRE([group.appearance.name
		            isEqual:NSAppearanceNameDarkAqua],
		        "ax group dark appearance not applied");
		group.labelReads = 0;
		description = metadata(group, 0);
		REQUIRE(group.labelReads == 1 &&
		        [description[@"axLabel"] isEqual:@"Controls"],
		        "ax group label mismatch");
		REQUIRE([description[@"axControls"] count] == 2,
		        "ax group controls count mismatch");

		previous = NSApp.currentEvent;
		axViewClassFn = (TrayAxClassFn)dlsym(
			RTLD_DEFAULT, "mkd_tray_accessible_view_class");
		axMetaFn = (TrayAxMetaFn)dlsym(
			RTLD_DEFAULT, "mkd_tray_accessibility_metadata");
		REQUIRE(axViewClassFn && axMetaFn,
		        "tray accessibility symbols missing");
		{
			Class slotCls = axViewClassFn();
			NSView *slot = [[slotCls alloc]
			    initWithFrame:NSMakeRect(0, 0, 100, 48)];
			NSArray *children;
			id proxy;
			BOOL (^req)(NSString *) = ^BOOL(NSString *control) {
				NSString *cmd = [NSString
				    stringWithFormat:@"%@ %@", identity,
				                     control];
				const char *resp =
					call("remote-ax", cmd.UTF8String);

				return !strncmp(resp, "PASS:", 5);
			};

			((void (*)(id, SEL, BOOL (^)(NSString *)))objc_msgSend)(
				slot, sel_registerName("setTrayControlRequest:"),
				req);
			host = [[ControlHost alloc]
			    initWithContentRect:NSMakeRect(0, 0, 100, 48)
			              styleMask:NSWindowStyleMaskBorderless
			                backing:NSBackingStoreBuffered
			                  defer:YES];
			host.releasedWhenClosed = NO;
			host.contentView = slot;
			axMetaFn(slot, description);
			children = slot.accessibilityChildren;
			REQUIRE(children.count == 2,
			        "slot accessibilityChildren count mismatch");
			REQUIRE([children[0] accessibilityPerformPress] &&
			        group.first == 1,
			        "first proxy press failed");
			REQUIRE([children[1] accessibilityPerformPress] &&
			        group.second == 1,
			        "second proxy press failed");
			REQUIRE(NSApp.currentEvent == previous &&
			        host.windowNumber == -1,
			        "proxy press leaked event or host window");
			second.enabled = NO;
			REQUIRE(![children[1] accessibilityPerformPress] &&
			        group.second == 1,
			        "disabled proxy press acted");
			stale = description[@"axControls"][0][@"id"];
			group.controls = @[second];
			REQUIRE(strncmp(call("remote-ax",
			                     [NSString
			                         stringWithFormat:@"%@ %@",
			                                          identity,
			                                          stale]
			                         .UTF8String),
			                "PASS:", 5),
			        "stale control accepted");
			REQUIRE(group.first == 1 &&
			        ![children[0]
			            isAccessibilitySelectorAllowed:
			                @selector(
			                    accessibilityPerformIncrement)],
			        "button allowed increment");
			adjustable = [AdjustableControl new];
			group.controls = @[adjustable];
			description = metadata(group, 0);
			REQUIRE([description[@"axControls"] count] == 1,
			        "adjustable control metadata missing");
			axMetaFn(slot, description);
			proxy = slot.accessibilityChildren[0];
			REQUIRE([[proxy accessibilityRole]
			            isEqual:NSAccessibilitySliderRole] &&
			        [proxy isAccessibilitySelectorAllowed:
			                   @selector(
			                       accessibilityPerformIncrement)] &&
			        [proxy accessibilityPerformIncrement] &&
			        adjustable.value == 1 &&
			        [proxy accessibilityPerformDecrement] &&
			        adjustable.value == 0 &&
			        NSApp.currentEvent == previous,
			        "adjustable proxy increment/decrement failed");
			adjustable.disabled = YES;
			REQUIRE(![proxy accessibilityPerformIncrement] &&
			        adjustable.value == 0,
			        "disabled adjustable acted");
			adjustable.disabled = NO;
			group.controls = @[];
			REQUIRE(![proxy accessibilityPerformDecrement] &&
			        adjustable.value == 0 &&
			        NSApp.currentEvent == previous,
			        "removed adjustable acted");
		}

		REQUIRE(!statusWindowSources(),
		        "ax test leaked status source window");
		REQUIRE(!strncmp(call("restore", ""), "PASS:", 5),
		        "ax restore failed");
		REQUIRE(group.window == native && group.superview == parent,
		        "ax original model not restored");
		[NSStatusBar.systemStatusBar removeStatusItem:item];
		item = nil;
		if (host) {
			[host close];
			host = nil;
		}
		checkExtendedInput(fix.directory.UTF8String, call, state,
		                   metadata);
	} @finally {
		if (item)
			[NSStatusBar.systemStatusBar removeStatusItem:item];
		if (host)
			[host close];
		cleanupFixture(&fix);
	}
	puts("PASS: runtime multi-control AX, extended input, fuzz table, "
	     "disabled/stale rejection, zero status backings and restoration");
}

/* --- Consolidated --order mode (from status-order-runtime.m, 1 cycle) --- */

@interface OrderHostedView : NSView
@end
@implementation OrderHostedView
- (BOOL)mkdOwnTrayView { return YES; }
- (BOOL)mkdWindowlessTrayView { return NO; }
@end

static void
forgetOrderDefaultsForPrefix(NSString *prefix)
{
	NSUserDefaults *defaults = NSUserDefaults.standardUserDefaults;
	static NSString *const kinds[2] = { @"NSStatusItem Preferred Position ",
	                                    @"NSStatusItem Visible " };
	static NSString *const suff[2] = { @"-A", @"-C" };
	int i, j;

	if (!prefix.length)
		return;
	for (i = 0; i < 2; i++)
		for (j = 0; j < 2; j++) {
			NSString *k = [kinds[i]
			    stringByAppendingString:
			        [prefix stringByAppendingString:suff[j]]];

			if ([defaults objectForKey:k])
				[defaults removeObjectForKey:k];
		}
}

static BOOL
surfacesOrdered(NSString *expected)
{
	NSArray *surfaces = orderGroup[@"surfaces"];
	struct MkdStatusOrder ord[8];
	size_t n = 0, i;

	if (![surfaces isKindOfClass:NSArray.class] ||
	    surfaces.count != expected.length || surfaces.count > 8)
		return NO;
	for (i = 0; i < surfaces.count; i++) {
		NSDictionary *src = surfaces[i];
		id pos = src[@"position"];
		id seq = src[@"sequence"];

		if (![src isKindOfClass:NSDictionary.class])
			return NO;
		if (![seq isKindOfClass:NSNumber.class])
			seq = src[@"window"];
		ord[n++] = (struct MkdStatusOrder){
			.position = [pos isKindOfClass:NSNumber.class] ?
			                    [pos doubleValue] :
			                    HUGE_VAL,
			.sequence = [seq unsignedLongLongValue],
			.index = i,
			.value = (__bridge void *)src
		};
	}
	mkd_status_order(ord, n);
	for (i = 0; i < n; i++) {
		NSDictionary *entry = (__bridge NSDictionary *)ord[i].value;
		unsigned slot = [expected characterAtIndex:i] - 'A';
		uint64_t ident = [entry[@"window"] unsignedLongLongValue];

		if (![entry[@"raster"] boolValue] ||
		    ident != orderIdentities[slot])
			return NO;
	}
	return YES;
}

static void
verifyOrderState(Call call, NSString *expected)
{
	REQUIRE(!strncmp(call("verify", ""), "PASS:", 5),
	        "order verify failed");
	if (!test_pump_runloop_until(^BOOL {
		    return surfacesOrdered(expected);
	    },
	                             3.0)) {
		fprintf(stderr, "expected=%s group=%s\n", expected.UTF8String,
		        orderGroup.description.UTF8String);
		REQUIRE(0, "order state mismatch");
	}
}

static void
testOrderOnly(void)
{
	struct StatusFixture fix;
	NSString *ns, *firstkey, *lastkey;
	NSStatusItem *first = nil, *hosted = nil, *last = nil;
	NSView *view;
	Call call = NULL;
	NSDictionary *(*state)(NSStatusItem *);
	NSDictionary *arguments = nil;
	NSUserDefaults *defaults = NSUserDefaults.standardUserDefaults;
	NSMutableDictionary *saved;
	uint64_t ids[3];

	orderGroup = nil;
	setupFixture(&fix, 1, 0);
	ns = NSUUID.UUID.UUIDString;
	firstkey = [@"NSStatusItem Preferred Position "
	    stringByAppendingString:[ns stringByAppendingString:@"-A"]];
	lastkey = [@"NSStatusItem Preferred Position "
	    stringByAppendingString:[ns stringByAppendingString:@"-C"]];
	first = [NSStatusBar.systemStatusBar statusItemWithLength:24];
	first.button.title = @"A";
	ids[0] = (uint64_t)first.button.window.windowNumber;
	hosted = [NSStatusBar.systemStatusBar statusItemWithLength:24];
	view = [[OrderHostedView alloc] initWithFrame:NSMakeRect(0, 0, 24, 22)];
	test_status_set_view(hosted, view);
	ids[1] = (uint64_t)view.window.windowNumber;
	last = [NSStatusBar.systemStatusBar statusItemWithLength:24];
	last.button.title = @"C";
	ids[2] = (uint64_t)last.button.window.windowNumber;

	arguments = [[defaults volatileDomainForName:NSArgumentDomain] copy];

	@try {
		call = (Call)dlsym(fix.library, "mkd_menubar_status_call");
		state = dlsym(fix.library, "mkd_status_lifecycle_state");
		REQUIRE(call && state, "order runtime symbols missing");
		REQUIRE(ids[0] && ids[0] < ids[1] && ids[1] < ids[2],
		        "initial native window numbers not ordered");

		REQUIRE(!strncmp(call("set", fix.directory.UTF8String),
		                 "PASS:", 5),
		        "order set failed");
		call("remote-status-layout",
		     [NSString stringWithFormat:@"%d 1000 -20000 48 1",
		                                getpid()]
		         .UTF8String);
		orderIdentities[0] =
			[state(first)[@"identity"] unsignedLongLongValue];
		orderIdentities[1] =
			[state(hosted)[@"identity"] unsignedLongLongValue];
		orderIdentities[2] =
			[state(last)[@"identity"] unsignedLongLongValue];
		REQUIRE(orderIdentities[0] > UINT32_MAX &&
		        orderIdentities[1] > UINT32_MAX &&
		        orderIdentities[2] > UINT32_MAX,
		        "order identities not windowless");

		verifyOrderState(call, @"ABC");
		hosted.visible = NO;
		verifyOrderState(call, @"AC");
		hosted.visible = YES;
		verifyOrderState(call, @"ABC");

		saved = [arguments mutableCopy] ?: [NSMutableDictionary new];
		saved[firstkey] = @100;
		saved[lastkey] = @50;
		[defaults setVolatileDomain:saved forName:NSArgumentDomain];
		first.autosaveName = [ns stringByAppendingString:@"-A"];
		last.autosaveName = [ns stringByAppendingString:@"-C"];
		verifyOrderState(call, @"CAB");

		first.autosaveName = nil;
		last.autosaveName = nil;
		[defaults setVolatileDomain:arguments ?: @{}
		                    forName:NSArgumentDomain];
		verifyOrderState(call, @"ABC");

		REQUIRE(!strncmp(call("restore", ""), "PASS:", 5),
		        "order restore failed");
		fix.restored = 1;
		REQUIRE(test_pump_runloop_until(^BOOL {
			        return first.button.window && view.window &&
			               last.button.window;
		        },
		                                3.0),
		        "order restore did not return native windows");
	} @finally {
		first.autosaveName = nil;
		last.autosaveName = nil;
		[defaults setVolatileDomain:arguments ?: @{}
		                    forName:NSArgumentDomain];
		if (call && !fix.restored) {
			call("restore", "");
			fix.restored = 1;
		}
		if (first)
			[NSStatusBar.systemStatusBar removeStatusItem:first];
		if (hosted)
			[NSStatusBar.systemStatusBar removeStatusItem:hosted];
		if (last)
			[NSStatusBar.systemStatusBar removeStatusItem:last];
		forgetOrderDefaultsForPrefix(ns);
		cleanupFixture(&fix);
	}
	puts("PASS: 1-cycle mixed status item order, visibility, saved "
	     "positions and restoration");
}

int
main(int argc, char **argv)
{
	@autoreleasepool {
		const char *envCh = getenv("MKD_PANEL_CHANNEL");
		int rc = 0;

		setvbuf(stdout, NULL, _IONBF, 0);
		if (!envCh || !*envCh) {
			const char *tag = (argc == 3 && argv[2][0] == '-' &&
			                   argv[2][1] == '-') ?
			                          argv[2] + 2 :
			                          "run";
			NSString *ch = [NSString
				stringWithFormat:@"test-%s-%d", tag, getpid()];
			setenv("MKD_PANEL_CHANNEL", ch.UTF8String, 1);
		}
		if (argc != 3) {
			fputs("usage: menubar-status-test STATUS.dylib MODE\n",
			      stderr);
			return 2;
		}
		runtimePath = argv[1];
		test_app_init(0);
		@try {
			installLocalIPC();
			installOffscreenPopoverHook();
			installAgWindowHooks();
			sharedRuntimeLib = dlopen(resolvedRuntime(),
			                          RTLD_NOW | RTLD_LOCAL);
			require(sharedRuntimeLib != NULL,
			        "status runtime load failed");
			bindPubSink(sharedRuntimeLib, localPubSink);
			if (!strcmp(argv[2], "--suite")) {
				testHiddenItemOnly();
				testWindowlessTrayOnly();
				testAxInputOnly();
				testOrderOnly();
				testTrackingOnly();
				testBannerOnly();
			} else if (!strcmp(argv[2], "--suite-core")) {
				testHiddenItemOnly();
				testWindowlessTrayOnly();
				testAxInputOnly();
				testOrderOnly();
			} else if (!strcmp(argv[2], "--suite-popups")) {
				testTrackingOnly();
				testBannerOnly();
			} else if (!strcmp(argv[2], "--hidden-item-only")) {
				testHiddenItemOnly();
			} else if (!strcmp(argv[2], "--windowless-tray-only")) {
				testWindowlessTrayOnly();
			} else if (!strcmp(argv[2], "--tracking-only")) {
				testTrackingOnly();
			} else if (!strcmp(argv[2], "--banner")) {
				testBannerOnly();
			} else if (!strcmp(argv[2], "--ax-input")) {
				testAxInputOnly();
			} else if (!strcmp(argv[2], "--order")) {
				testOrderOnly();
			} else {
				rc = 2;
			}
		} @catch (NSException *ex) {
			fprintf(stderr, "%s\n", ex.reason.UTF8String);
			rc = 1;
		} @finally {
			if (sharedRuntimeLib) {
				bindPubSink(sharedRuntimeLib, NULL);
				dlclose(sharedRuntimeLib);
				sharedRuntimeLib = NULL;
			}
			removeAgWindowHooks();
			removeOffscreenPopoverHook();
			removeLocalIPC();
		}
		return rc;
	}
}
