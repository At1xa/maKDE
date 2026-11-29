/*
 * Own-process contract test for system banner placement across MenuBarAgent
 * (MenuBarCore.DisplayItemAppKitWindow) and ControlCenter
 * (ControlCenterApp.SystemBannerWindow).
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
#include <unistd.h>

#include "../src/objc.h"
#include "../src/menubar/status-pixels.h"

typedef const char *(*Call)(const char *, const char *);

@interface MockBannerController : NSObject {
@public
	id statusItem;
}
@end
@implementation MockBannerController
@end

static void
require(int ok, const char *msg)
{
	if (!ok)
		@throw [NSException exceptionWithName:@"StatusBannerTest"
		    reason:@(msg) userInfo:nil];
}

static unsigned long
parseBannerPlacements(const char *statusLine)
{
	const char *p = strstr(statusLine, "bannerPlacements=");

	REQUIRE(p != NULL, "missing bannerPlacements in status line");
	return strtoul(p + strlen("bannerPlacements="), NULL, 10);
}

static id
swiftInitWindow(id self, SEL _cmd, NSRect rect)
{
	struct objc_super sup = {self, [NSWindow class]};
	(void)_cmd;
	return ((id (*)(struct objc_super *, SEL, NSRect, NSUInteger,
	    NSBackingStoreType, BOOL))objc_msgSendSuper)(&sup,
	    @selector(initWithContentRect:styleMask:backing:defer:),
	    rect, NSWindowStyleMaskBorderless, NSBackingStoreBuffered, NO);
}

static id
agentInitWindow(id self, SEL _cmd, NSRect rect, NSUInteger style,
    NSBackingStoreType backing, BOOL defer)
{
	struct objc_super sup = {self, [NSWindow class]};
	(void)_cmd;
	return ((id (*)(struct objc_super *, SEL, NSRect, NSUInteger,
	    NSBackingStoreType, BOOL))objc_msgSendSuper)(&sup,
	    @selector(initWithContentRect:styleMask:backing:defer:),
	    rect, style, backing, defer);
}

static void
registerTestClasses(void)
{
	Class agentCls, ccCls, ctrlCls;
	NSUInteger size = sizeof(id), align = (NSUInteger)log2((double)size);

	if (!objc_getClass("MenuBarCore.DisplayItemAppKitWindow")) {
		agentCls = objc_allocateClassPair([NSWindow class],
		    "MenuBarCore.DisplayItemAppKitWindow", 0);
		REQUIRE(agentCls != Nil, "allocate agent class failed");
		class_addMethod(agentCls,
		    @selector(initWithContentRect:styleMask:backing:defer:),
		    (IMP)agentInitWindow,
		    "@68@0:8{CGRect={CGPoint=dd}{CGSize=dd}}16Q48Q56B64");
		class_addMethod(agentCls,
		    @selector(initSwiftWithContentRect:),
		    (IMP)swiftInitWindow,
		    "@48@0:8{CGRect={CGPoint=dd}{CGSize=dd}}16");
		objc_registerClassPair(agentCls);
	}
	ctrlCls = [MockBannerController class];
	(void)ctrlCls;
	if (!objc_getClass("ControlCenterApp.SystemBannerWindow")) {
		ccCls = objc_allocateClassPair([NSPanel class],
		    "ControlCenterApp.SystemBannerWindow", 0);
		REQUIRE(ccCls != Nil, "allocate cc banner class failed");
		REQUIRE(class_addIvar(ccCls, "controller", size, align, "@"),
		    "add controller ivar failed");
		objc_registerClassPair(ccCls);
	}
}

static NSWindow *
newAgentWindow(NSRect rect, NSInteger level, NSString *ident)
{
	Class cls = objc_getClass("MenuBarCore.DisplayItemAppKitWindow");
	NSWindow *win = ((id (*)(id, SEL, NSRect))objc_msgSend)(
	    [cls alloc], @selector(initSwiftWithContentRect:), rect);

	REQUIRE(win != nil, "alloc agent window failed");
	[win setReleasedWhenClosed:NO];
	[win setLevel:level];
	[win setCollectionBehavior:0x50];
	if (ident) {
		[win setIdentifier:ident];
		[win setAccessibilityIdentifier:ident];
	}
	return win;
}

static void
postRemoteSlots(NSString *channel, int pid, NSArray *slots, BOOL *acked)
{
	NSDictionary *payload = @{@"pid": @(pid), @"slots": slots};
	NSString *json = test_json_str(payload);

	*acked = NO;
	[NSDistributedNotificationCenter.defaultCenter
	    postNotificationName:channel object:json userInfo:nil
	    deliverImmediately:YES];
	REQUIRE(test_pump_runloop_until(^BOOL{ return *acked; }, 3.0),
	    "timed out waiting for banner-slots delivery");
}

int
main(int argc, char **argv)
{
	@autoreleasepool {
		Call call = NULL;
		void *library = NULL;
		char dir[PATH_MAX] = "";
		NSString *channel, *slotsNotif, *trayNotif, *pixelService;
		NSWindow *barPre = nil, *bannerPre = nil, *barNew = nil;
		NSWindow *volBanner = nil, *brightBanner = nil;
		NSWindow *kbdBanner = nil;
		NSPanel *legacyBanner = nil;
		MockBannerController *ctrl = nil;
		NSStatusItem *soundItem = nil, *bentoItem = nil;
		NSScreen *screen;
		NSRect scr, soundSlot, ccSlot, botSound;
		NSMutableArray *allWindows = [NSMutableArray array];
		mach_port_t receiver = MACH_PORT_NULL;
		id slotsObs = nil, trayObs = nil;
		__block BOOL slotsAcked = NO;
		__block NSArray *latestSlots = nil;
		__block NSArray *trayMeta = nil;
		CGFloat topEdge, botEdge, panelH = 48.0, expX, expY;
		unsigned long placements;
		uint64_t soundId = 0, bentoId = 0;
		const char *st;
		int result = 1;

		if (argc != 2 || !getenv("MAK4_PANEL_CHANNEL"))
			return 2;
		test_app_init(0);
		registerTestClasses();
		test_mkdtemp(dir, sizeof(dir), "mak4-banner");
		screen = NSScreen.mainScreen ? NSScreen.mainScreen :
		    NSScreen.screens.firstObject;
		REQUIRE(screen != nil, "no NSScreen available");
		scr = screen.frame;
		topEdge = NSMaxY(scr) - panelH;
		botEdge = NSMinY(scr) + panelH;
		soundSlot = NSMakeRect(NSMaxX(scr) - 220, topEdge, 28, panelH);
		ccSlot = NSMakeRect(NSMaxX(scr) - 60, topEdge, 28, panelH);
		botSound = NSMakeRect(NSMaxX(scr) - 220, NSMinY(scr),
		    28, panelH);

		@try {
			library = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
			REQUIRE(library != NULL, "runtime load failed");
			call = (Call)dlsym(library, "mak4_menubar_status_call");
			REQUIRE(call != NULL, "runtime entry missing");
			channel = @(getenv("MAK4_PANEL_CHANNEL"));
			pixelService = [NSString stringWithFormat:
			    @"org.mak4.panel.status-pixels.%@", channel];
			REQUIRE(mak4_status_pixels_listen(
			    pixelService.UTF8String, &receiver) ==
			    KERN_SUCCESS, "pixel receiver unavailable");
			slotsNotif = [NSString stringWithFormat:
			    @"org.mak4.panel.banner-slots.%@", channel];
			trayNotif = [NSString stringWithFormat:
			    @"org.mak4.panel.tray-surfaces.%@", channel];

			slotsObs = [NSDistributedNotificationCenter.defaultCenter
			    addObserverForName:slotsNotif object:nil
			    queue:NSOperationQueue.mainQueue
			    usingBlock:^(NSNotification *note) {
				NSData *d = [note.object
				    dataUsingEncoding:NSUTF8StringEncoding];
				NSDictionary *obj = d ? [NSJSONSerialization
				    JSONObjectWithData:d options:0 error:nil] :
				    nil;
				if ([obj isKindOfClass:[NSDictionary class]])
					latestSlots = obj[@"slots"];
				slotsAcked = YES;
			}];
			trayObs = [NSDistributedNotificationCenter.defaultCenter
			    addObserverForName:trayNotif object:nil
			    queue:NSOperationQueue.mainQueue
			    usingBlock:^(NSNotification *note) {
				NSData *d = [note.object
				    dataUsingEncoding:NSUTF8StringEncoding];
				NSDictionary *obj = d ? [NSJSONSerialization
				    JSONObjectWithData:d options:0 error:nil] :
				    nil;
				if ([obj[@"pid"] intValue] == getpid())
					trayMeta = obj[@"surfaces"];
			}];

			st = call("verify", "");
			REQUIRE(strstr(st, "bannerHook=off,") != NULL,
			    "initial bannerHook not off");
			REQUIRE(parseBannerPlacements(st) == 0,
			    "initial bannerPlacements not zero");

			/* Pre-existing bar vs banner agent windows. */
			barPre = newAgentWindow(
			    NSMakeRect(NSMinX(scr) + 20, topEdge, 120, 24),
			    24, @"menu-bar-window");
			[allWindows addObject:barPre];
			[barPre orderFront:nil];
			REQUIRE(barPre.isVisible && barPre.windowNumber > 0,
			    "pre-existing bar failed to open");

			bannerPre = newAgentWindow(
			    NSMakeRect(NSMinX(scr) + 20, NSMinY(scr) + 20,
			        240, 64),
			    101, @"volume-system-banner");
			[allWindows addObject:bannerPre];
			[bannerPre orderFront:nil];
			REQUIRE(bannerPre.isVisible &&
			    bannerPre.windowNumber > 0,
			    "pre-existing banner failed to open");

			test_write_bar_json(@(dir), @{
				@"location": @"top",
				@"thickness": @((int)panelH),
				@"integrated": @YES,
				@"customViews": @YES
			});
			REQUIRE(!strncmp(call("set", dir), "PASS:", 5),
			    "set failed");

			REQUIRE(!barPre.isVisible && barPre.windowNumber <= 0,
			    "pre-existing level-24 bar window was not retired");
			REQUIRE(bannerPre.isVisible &&
			    bannerPre.windowNumber > 0,
			    "pre-existing level-101 banner was retired");
			[bannerPre orderOut:nil];
			REQUIRE(!bannerPre.isVisible,
			    "pre-existing banner failed to dismiss");

			st = call("verify", "");
			REQUIRE(strstr(st, "bannerHook=on,") != NULL,
			    "bannerHook did not enable");
			REQUIRE(parseBannerPlacements(st) == 0,
			    "unexpected placements on set");

			/* Post-set level-24 bar windows remain retired. */
			barNew = newAgentWindow(
			    NSMakeRect(NSMinX(scr) + 40, topEdge, 140, 24),
			    24, @"menu-bar-new");
			[allWindows addObject:barNew];
			[barNew orderFront:nil];
			REQUIRE(!barNew.isVisible,
			    "new level-24 bar ordered front on orderFront");
			[barNew orderFrontRegardless];
			REQUIRE(!barNew.isVisible,
			    "new level-24 bar ordered on orderFrontRegardless");

			/* Sync remote ControlCenter slots and place banners. */
			postRemoteSlots(slotsNotif, getpid() + 100000, @[
				@{@"applet": @"sound",
				  @"scene": @"com.apple.menuextra.sound",
				  @"frame": NSStringFromRect(soundSlot),
				  @"edge": @(topEdge),
				  @"spacing": @4},
				@{@"applet": @"controlcenter",
				  @"scene":
				      @"com.apple.menuextra.controlcenter",
				  @"frame": NSStringFromRect(ccSlot),
				  @"edge": @(topEdge),
				  @"spacing": @4}
			], &slotsAcked);

			volBanner = newAgentWindow(
			    NSMakeRect(NSMinX(scr) + 10, NSMinY(scr) + 10,
			        240, 64),
			    101, @"volume-system-banner");
			[allWindows addObject:volBanner];
			[volBanner orderFront:nil];
			REQUIRE(volBanner.isVisible &&
			    volBanner.windowNumber > 0,
			    "volume banner failed to become visible");
			REQUIRE(volBanner.level == 101 &&
			    volBanner.collectionBehavior == 0x50,
			    "volume banner level/behavior altered");
			expX = round(NSMidX(soundSlot) - 240.0 / 2.0);
			if (expX + 240.0 > NSMaxX(scr) - 4.0)
				expX = NSMaxX(scr) - 4.0 - 240.0;
			expY = topEdge - 64.0;
			REQUIRE(fabs(volBanner.frame.origin.x - expX) < 1.0 &&
			    fabs(volBanner.frame.origin.y - expY) < 1.0,
			    "volume banner not anchored below sound slot");
			REQUIRE(parseBannerPlacements(call("verify", "")) == 1,
			    "volume banner placement count mismatch");
			[volBanner orderOut:nil];
			REQUIRE(!volBanner.isVisible,
			    "volume banner did not dismiss on orderOut");

			/* Fallback to controlcenter when display/keyboard hidden. */
			brightBanner = newAgentWindow(
			    NSMakeRect(NSMinX(scr), NSMinY(scr), 240, 56),
			    101, @"display-brightness-system-banner");
			[allWindows addObject:brightBanner];
			[brightBanner orderFront:nil];
			expX = NSMaxX(scr) - 4.0 - 240.0;
			expY = topEdge - 56.0;
			REQUIRE(brightBanner.isVisible &&
			    fabs(brightBanner.frame.origin.x - expX) < 1.0 &&
			    fabs(brightBanner.frame.origin.y - expY) < 1.0,
			    "display banner did not fall back to controlcenter");

			kbdBanner = newAgentWindow(
			    NSMakeRect(NSMinX(scr), NSMinY(scr), 220, 52),
			    101, @"keyboard-brightness-system-banner");
			[allWindows addObject:kbdBanner];
			[kbdBanner orderFront:nil];
			expX = NSMaxX(scr) - 4.0 - 220.0;
			expY = topEdge - 52.0;
			REQUIRE(kbdBanner.isVisible &&
			    fabs(kbdBanner.frame.origin.x - expX) < 1.0 &&
			    fabs(kbdBanner.frame.origin.y - expY) < 1.0,
			    "keyboard banner did not fall back to controlcenter");
			[brightBanner orderOut:nil];
			[kbdBanner orderOut:nil];
			REQUIRE(parseBannerPlacements(call("verify", "")) == 3,
			    "fallback placement count mismatch");

			/* Update via setFrame:display:NO + orderFront:nil (1 count). */
			[volBanner setFrame:NSMakeRect(NSMinX(scr) + 20,
			    NSMinY(scr) + 20, 260, 72) display:NO];
			[volBanner orderFront:nil];
			expX = round(NSMidX(soundSlot) - 260.0 / 2.0);
			if (expX + 260.0 > NSMaxX(scr) - 4.0)
				expX = NSMaxX(scr) - 4.0 - 260.0;
			expY = topEdge - 72.0;
			REQUIRE(fabs(volBanner.frame.origin.x - expX) < 1.0 &&
			    fabs(volBanner.frame.origin.y - expY) < 1.0,
			    "updated volume banner did not re-anchor");
			REQUIRE(parseBannerPlacements(call("verify", "")) == 4,
			    "setFrame + orderFront double counted placement");
			[volBanner orderOut:nil];

			/* Bottom panel places banner above slot edge. */
			postRemoteSlots(slotsNotif, getpid() + 100000, @[
				@{@"applet": @"sound",
				  @"frame": NSStringFromRect(botSound),
				  @"edge": @(botEdge),
				  @"spacing": @4}
			], &slotsAcked);
			[volBanner setFrame:NSMakeRect(0, 0, 240, 64)
			    display:NO];
			expX = round(NSMidX(botSound) - 240.0 / 2.0);
			if (expX + 240.0 > NSMaxX(scr) - 4.0)
				expX = NSMaxX(scr) - 4.0 - 240.0;
			REQUIRE(fabs(volBanner.frame.origin.x - expX) < 1.0 &&
			    fabs(volBanner.frame.origin.y - botEdge) < 1.0,
			    "bottom panel banner not placed above slot");
			REQUIRE(parseBannerPlacements(call("verify", "")) == 5,
			    "bottom banner placement count mismatch");

			/* Local tray publication & legacy SystemBannerWindow path. */
			soundItem = [NSStatusBar.systemStatusBar
			    statusItemWithLength:28];
			soundItem.button.title = @"Vol";
			objc_setAssociatedObject(soundItem.button,
			    sel_registerName("mak4TrayApplet"), @"sound",
			    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
			soundItem.visible = YES;

			bentoItem = [NSStatusBar.systemStatusBar
			    statusItemWithLength:28];
			bentoItem.autosaveName = @"BentoBox";
			bentoItem.button.title = @"CC";
			bentoItem.visible = YES;

			call("remote-status-layout", [NSString stringWithFormat:
			    @"%d %.0f %.0f %.0f 1", getpid(), NSMaxX(scr) - 20,
			    topEdge, panelH].UTF8String);
			REQUIRE(test_pump_runloop_until(^BOOL{
			    return trayMeta.count == 2;
			}, 3.0), "timed out waiting for local tray surfaces");
			for (NSDictionary *m in trayMeta) {
				if ([m[@"applet"] isEqual:@"sound"])
					soundId =
					    [m[@"window"] unsignedLongLongValue];
				else
					bentoId =
					    [m[@"window"] unsignedLongLongValue];
			}
			REQUIRE(soundId && bentoId, "missing item ids");

			slotsAcked = NO;
			call("remote-layout", test_json_str(@[
				@{@"window": @(soundId),
				  @"frame": NSStringFromRect(soundSlot),
				  @"visible": @YES,
				  @"popup": @(topEdge),
				  @"popupSpacing": @4,
				  @"scale": @1},
				@{@"window": @(bentoId),
				  @"frame": NSStringFromRect(ccSlot),
				  @"visible": @YES,
				  @"popup": @(topEdge),
				  @"popupSpacing": @4,
				  @"scale": @1}
			]).UTF8String);
			REQUIRE(test_pump_runloop_until(^BOOL{
			    return slotsAcked && latestSlots.count == 2;
			}, 3.0), "local slots did not broadcast over DNC");

			ctrl = [MockBannerController new];
			ctrl->statusItem = soundItem;
			legacyBanner = [[objc_getClass(
			    "ControlCenterApp.SystemBannerWindow") alloc]
			    initWithContentRect:NSMakeRect(NSMinX(scr),
			        NSMinY(scr), 200, 50)
			    styleMask:NSWindowStyleMaskBorderless
			    backing:NSBackingStoreBuffered defer:NO];
			[allWindows addObject:legacyBanner];
			[legacyBanner setReleasedWhenClosed:NO];
			[legacyBanner setLevel:0];
			[legacyBanner setCollectionBehavior:0];
			object_setIvar(legacyBanner,
			    class_getInstanceVariable([legacyBanner class],
			        "controller"),
			    ctrl);
			placements = parseBannerPlacements(call("verify", ""));
			[legacyBanner setFrame:NSMakeRect(10, 10, 200, 50)
			    display:NO animate:NO];
			[legacyBanner orderFront:nil];
			expX = round(NSMidX(soundSlot) - 200.0 / 2.0);
			if (expX + 200.0 > NSMaxX(scr) - 4.0)
				expX = NSMaxX(scr) - 4.0 - 200.0;
			expY = topEdge - 50.0;
			REQUIRE(legacyBanner.isVisible &&
			    fabs(legacyBanner.frame.origin.x - expX) < 1.0 &&
			    fabs(legacyBanner.frame.origin.y - expY) < 1.0,
			    "legacy SystemBannerWindow did not anchor");
			REQUIRE(legacyBanner.level == 101 &&
			    (legacyBanner.collectionBehavior & 2) == 2,
			    "legacy banner level/Space behavior not enforced");
			REQUIRE(parseBannerPlacements(call("verify", "")) ==
			    placements + 1,
			    "legacy setFrame:display:animate: + orderFront double counted");

			/* Restore reverts level/behavior, hooks, and observers. */
			REQUIRE(!strncmp(call("restore", ""), "PASS:", 5),
			    "restore failed");
			REQUIRE(legacyBanner.level == 0 &&
			    legacyBanner.collectionBehavior == 0,
			    "restore did not revert legacy banner properties");
			[legacyBanner orderOut:nil];
			[barNew orderFront:nil];
			REQUIRE(barNew.isVisible,
			    "restore did not unhook DisplayItemAppKitWindow");
			[barNew orderOut:nil];
			st = call("verify", "");
			REQUIRE(strstr(st, "bannerHook=off,") != NULL,
			    "bannerHook still active after restore");
			REQUIRE(strstr(st, "observers=0,") != NULL,
			    "observers remained after restore");

			/* Second set/restore cycle cleans up identically. */
			REQUIRE(!strncmp(call("set", dir), "PASS:", 5),
			    "second set failed");
			REQUIRE(strstr(call("verify", ""),
			    "bannerHook=on,") != NULL,
			    "bannerHook not on during second cycle");
			REQUIRE(!strncmp(call("restore", ""), "PASS:", 5),
			    "second restore failed");
			st = call("verify", "");
			REQUIRE(strstr(st, "bannerHook=off,") != NULL &&
			    strstr(st, "observers=0,") != NULL,
			    "second restore leaked hook or observers");

			puts("PASS: system banner visibility, placement, "
			     "fallback, and restore verified");
			result = 0;
		} @catch (NSException *ex) {
			fprintf(stderr, "FAIL: %s\n", ex.reason.UTF8String);
		} @finally {
			if (call)
				call("restore", "");
			for (NSWindow *w in allWindows)
				[w orderOut:nil];
			if (soundItem)
				[NSStatusBar.systemStatusBar
				    removeStatusItem:soundItem];
			if (bentoItem)
				[NSStatusBar.systemStatusBar
				    removeStatusItem:bentoItem];
			if (slotsObs)
				[NSDistributedNotificationCenter.defaultCenter
				    removeObserver:slotsObs];
			if (trayObs)
				[NSDistributedNotificationCenter.defaultCenter
				    removeObserver:trayObs];
			if (MACH_PORT_VALID(receiver))
				mak4_status_pixels_close(receiver);
			if (dir[0])
				test_rmtree(dir);
		}
		return result;
	}
}
