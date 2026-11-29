/* Own-process contract test for system banner placement across MenuBarAgent
 * and ControlCenter. */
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
@public id statusItem;
}
@end
@implementation MockBannerController
@end

static void require(int ok, const char *msg) {
	if (!ok) @throw [NSException exceptionWithName:@"StatusBannerTest" reason:@(msg) userInfo:nil];
}
static unsigned long parsePlacements(const char *st) {
	const char *p = strstr(st, "bannerPlacements=");
	REQUIRE(p != NULL, "missing bannerPlacements");
	return strtoul(p + strlen("bannerPlacements="), NULL, 10);
}
static id jsonObj(NSNotification *note) {
	NSData *d = [note.object dataUsingEncoding:NSUTF8StringEncoding];
	return d ? [NSJSONSerialization JSONObjectWithData:d options:0 error:nil] : nil;
}
static id swiftInitWin(id self, SEL _cmd, NSRect rect) {
	struct objc_super sup = {self, [NSWindow class]};
	(void)_cmd;
	return ((id (*)(struct objc_super *, SEL, NSRect, NSUInteger, NSBackingStoreType, BOOL))
	    objc_msgSendSuper)(&sup, @selector(initWithContentRect:styleMask:backing:defer:),
	    rect, NSWindowStyleMaskBorderless, NSBackingStoreBuffered, NO);
}
static id agentInitWin(id self, SEL _cmd, NSRect r, NSUInteger s, NSBackingStoreType b, BOOL df) {
	struct objc_super sup = {self, [NSWindow class]};
	(void)_cmd;
	return ((id (*)(struct objc_super *, SEL, NSRect, NSUInteger, NSBackingStoreType, BOOL))
	    objc_msgSendSuper)(&sup, @selector(initWithContentRect:styleMask:backing:defer:), r, s, b, df);
}
static void registerClasses(void) {
	Class a, c;
	NSUInteger sz = sizeof(id);
	if (!objc_getClass("MenuBarCore.DisplayItemAppKitWindow")) {
		a = objc_allocateClassPair([NSWindow class], "MenuBarCore.DisplayItemAppKitWindow", 0);
		REQUIRE(a != Nil, "alloc agent class failed");
		class_addMethod(a, @selector(initWithContentRect:styleMask:backing:defer:),
		    (IMP)agentInitWin, "@68@0:8{CGRect={CGPoint=dd}{CGSize=dd}}16Q48Q56B64");
		class_addMethod(a, @selector(initSwiftWithContentRect:), (IMP)swiftInitWin,
		    "@48@0:8{CGRect={CGPoint=dd}{CGSize=dd}}16");
		objc_registerClassPair(a);
	}
	(void)[MockBannerController class];
	if (!objc_getClass("ControlCenterApp.SystemBannerWindow")) {
		c = objc_allocateClassPair([NSPanel class], "ControlCenterApp.SystemBannerWindow", 0);
		REQUIRE(c != Nil && class_addIvar(c, "controller", sz, (NSUInteger)log2(sz), "@"),
		    "register cc banner class failed");
		objc_registerClassPair(c);
	}
}
static NSWindow *newAgentWin(NSMutableArray *all, NSRect r, NSInteger lvl, NSString *ident) {
	NSWindow *w = ((id (*)(id, SEL, NSRect))objc_msgSend)(
	    [objc_getClass("MenuBarCore.DisplayItemAppKitWindow") alloc],
	    @selector(initSwiftWithContentRect:), r);
	REQUIRE(w != nil, "alloc agent window failed");
	w.releasedWhenClosed = NO; w.level = lvl; w.collectionBehavior = 0x50;
	if (ident) { w.identifier = ident; w.accessibilityIdentifier = ident; }
	[all addObject:w];
	return w;
}
static void postSlots(NSString *ch, int pid, NSArray *slots, BOOL *acked) {
	*acked = NO;
	[NSDistributedNotificationCenter.defaultCenter postNotificationName:ch
	    object:test_json_str(@{@"pid": @(pid), @"slots": slots}) userInfo:nil deliverImmediately:YES];
	REQUIRE(test_pump_runloop_until(^BOOL{ return *acked; }, 3.0), "banner-slots delivery timeout");
	REQUIRE(test_drain_main_queue(1.0), "main queue drain timeout");
}
static void checkAnchor(NSWindow *w, NSRect slot, NSRect scr, CGFloat yEdge, int top, int vis, const char *msg) {
	CGFloat bw = NSWidth(w.frame), bh = NSHeight(w.frame);
	CGFloat x = round(NSMidX(slot) - bw / 2.0), y = top ? yEdge - bh : yEdge;
	if (x + bw > NSMaxX(scr) - 4.0) x = NSMaxX(scr) - 4.0 - bw;
	REQUIRE((!vis || w.isVisible) && fabs(w.frame.origin.x - x) < 1.0 && fabs(w.frame.origin.y - y) < 1.0, msg);
}

int main(int argc, char **argv) { @autoreleasepool {
	Call call = NULL;
	void *lib = NULL;
	char dir[PATH_MAX] = "";
	NSString *ch, *slotsNotif, *trayNotif;
	NSWindow *barPre, *bannerPre, *barNew, *volB, *brightB, *kbdB;
	NSPanel *legacyB;
	MockBannerController *ctrl;
	NSStatusItem *soundItem = nil, *bentoItem = nil;
	NSScreen *screen;
	NSRect scr, soundSlot, ccSlot, botSound;
	NSMutableArray *wins = [NSMutableArray array];
	mach_port_t recv = MACH_PORT_NULL;
	id slotsObs = nil, trayObs = nil, dnc = NSDistributedNotificationCenter.defaultCenter;
	__block BOOL slotsAcked = NO;
	__block NSArray *latestSlots = nil, *trayMeta = nil;
	CGFloat topEdge, botEdge, panelH = 48.0;
	unsigned long placements;
	uint64_t soundId = 0, bentoId = 0;
	const char *st;
	int rc = 1;

	if (argc != 2 || !getenv("MAK4_PANEL_CHANNEL")) return 2;
	test_app_init(0); registerClasses(); test_mkdtemp(dir, sizeof(dir), "mak4-banner");
	screen = NSScreen.mainScreen ? NSScreen.mainScreen : NSScreen.screens.firstObject;
	REQUIRE(screen != nil, "no NSScreen");
	scr = screen.frame; topEdge = NSMaxY(scr) - panelH; botEdge = NSMinY(scr) + panelH;
	soundSlot = NSMakeRect(NSMaxX(scr) - 220, topEdge, 28, panelH);
	ccSlot = NSMakeRect(NSMaxX(scr) - 60, topEdge, 28, panelH);
	botSound = NSMakeRect(NSMaxX(scr) - 220, NSMinY(scr), 28, panelH);

	@try {
		lib = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
		REQUIRE(lib && (call = (Call)dlsym(lib, "mak4_menubar_status_call")), "runtime load failed");
		ch = @(getenv("MAK4_PANEL_CHANNEL"));
		REQUIRE(mak4_status_pixels_listen([NSString stringWithFormat:@"org.mak4.panel.status-pixels.%@", ch].UTF8String,
		    &recv) == KERN_SUCCESS, "pixel receiver unavailable");
		slotsNotif = [@"org.mak4.panel.banner-slots." stringByAppendingString:ch];
		trayNotif = [@"org.mak4.panel.tray-surfaces." stringByAppendingString:ch];
		slotsObs = [dnc addObserverForName:slotsNotif object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *n) {
			NSDictionary *o = jsonObj(n);
			if ([o isKindOfClass:[NSDictionary class]]) latestSlots = o[@"slots"];
			slotsAcked = YES;
		}];
		trayObs = [dnc addObserverForName:trayNotif object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *n) {
			NSDictionary *o = jsonObj(n);
			if ([o[@"pid"] intValue] == getpid()) trayMeta = o[@"surfaces"];
		}];

		st = call("verify", "");
		REQUIRE(strstr(st, "bannerHook=off,") && parsePlacements(st) == 0, "bad initial banner state");

		barPre = newAgentWin(wins, NSMakeRect(NSMinX(scr) + 20, topEdge, 120, 24), 24, @"menu-bar-window");
		bannerPre = newAgentWin(wins, NSMakeRect(NSMinX(scr) + 20, NSMinY(scr) + 20, 240, 64), 101, @"volume-system-banner");
		[barPre orderFront:nil]; [bannerPre orderFront:nil];
		REQUIRE(barPre.isVisible && barPre.windowNumber > 0 && bannerPre.isVisible && bannerPre.windowNumber > 0, "pre windows failed");

		test_write_bar_json(@(dir), @{@"location": @"top", @"thickness": @((int)panelH), @"integrated": @YES, @"customViews": @YES});
		REQUIRE(!strncmp(call("set", dir), "PASS:", 5), "set failed");
		REQUIRE(!barPre.isVisible && barPre.windowNumber <= 0, "pre bar not retired");
		REQUIRE(bannerPre.isVisible && bannerPre.windowNumber > 0, "pre banner retired");
		[bannerPre orderOut:nil];
		REQUIRE(!bannerPre.isVisible, "pre banner failed to dismiss");
		st = call("verify", "");
		REQUIRE(strstr(st, "bannerHook=on,") && parsePlacements(st) == 0, "post-set banner state invalid");

		barNew = newAgentWin(wins, NSMakeRect(NSMinX(scr) + 40, topEdge, 140, 24), 24, @"menu-bar-new");
		[barNew orderFront:nil]; REQUIRE(!barNew.isVisible, "level-24 ordered on orderFront");
		[barNew orderFrontRegardless]; REQUIRE(!barNew.isVisible, "level-24 ordered on orderFrontRegardless");

		postSlots(slotsNotif, getpid() + 100000, @[
			@{@"applet": @"sound", @"scene": @"com.apple.menuextra.sound", @"frame": NSStringFromRect(soundSlot), @"edge": @(topEdge), @"spacing": @4},
			@{@"applet": @"controlcenter", @"scene": @"com.apple.menuextra.controlcenter", @"frame": NSStringFromRect(ccSlot), @"edge": @(topEdge), @"spacing": @4}
		], &slotsAcked);

		volB = newAgentWin(wins, NSMakeRect(NSMinX(scr) + 10, NSMinY(scr) + 10, 240, 64), 101, @"volume-system-banner");
		[volB orderFront:nil];
		REQUIRE(volB.windowNumber > 0 && volB.level == 101 && volB.collectionBehavior == 0x50, "volume banner props altered");
		checkAnchor(volB, soundSlot, scr, topEdge, 1, 1, "volume banner not anchored below sound slot");
		REQUIRE(parsePlacements(call("verify", "")) == 1, "volume count mismatch");
		[volB orderOut:nil]; REQUIRE(!volB.isVisible, "volume banner failed dismiss");

		brightB = newAgentWin(wins, NSMakeRect(NSMinX(scr), NSMinY(scr), 240, 56), 101, @"display-brightness-system-banner");
		kbdB = newAgentWin(wins, NSMakeRect(NSMinX(scr), NSMinY(scr), 220, 52), 101, @"keyboard-brightness-system-banner");
		[brightB orderFront:nil]; checkAnchor(brightB, ccSlot, scr, topEdge, 1, 1, "display banner did not fall back");
		[kbdB orderFront:nil]; checkAnchor(kbdB, ccSlot, scr, topEdge, 1, 1, "keyboard banner did not fall back");
		[brightB orderOut:nil]; [kbdB orderOut:nil];
		REQUIRE(parsePlacements(call("verify", "")) == 3, "fallback placement count mismatch");

		[volB setFrame:NSMakeRect(NSMinX(scr) + 20, NSMinY(scr) + 20, 260, 72) display:NO];
		[volB orderFront:nil];
		checkAnchor(volB, soundSlot, scr, topEdge, 1, 1, "updated volume banner did not re-anchor");
		REQUIRE(parsePlacements(call("verify", "")) == 4, "setFrame + orderFront double counted");
		[volB orderOut:nil];

		postSlots(slotsNotif, getpid() + 100000, @[
			@{@"applet": @"sound", @"frame": NSStringFromRect(botSound), @"edge": @(botEdge), @"spacing": @4}
		], &slotsAcked);
		[volB setFrame:NSMakeRect(0, 0, 240, 64) display:NO];
		checkAnchor(volB, botSound, scr, botEdge, 0, 0, "bottom banner not above slot");
		REQUIRE(parsePlacements(call("verify", "")) == 5, "bottom placement count mismatch");

		soundItem = [NSStatusBar.systemStatusBar statusItemWithLength:28];
		soundItem.button.title = @"Vol";
		objc_setAssociatedObject(soundItem.button, sel_registerName("mak4TrayApplet"), @"sound", OBJC_ASSOCIATION_RETAIN_NONATOMIC);
		soundItem.visible = YES;
		bentoItem = [NSStatusBar.systemStatusBar statusItemWithLength:28];
		bentoItem.autosaveName = @"BentoBox"; bentoItem.button.title = @"CC"; bentoItem.visible = YES;

		call("remote-status-layout", [NSString stringWithFormat:@"%d %.0f %.0f %.0f 1", getpid(), NSMaxX(scr) - 20, topEdge, panelH].UTF8String);
		REQUIRE(test_pump_runloop_until(^BOOL{ return trayMeta.count == 2; }, 3.0), "local tray surfaces timeout");
		for (NSDictionary *m in trayMeta)
			if ([m[@"applet"] isEqual:@"sound"]) soundId = [m[@"window"] unsignedLongLongValue];
			else bentoId = [m[@"window"] unsignedLongLongValue];
		REQUIRE(soundId && bentoId, "missing item ids");

		slotsAcked = NO;
		call("remote-layout", test_json_str(@[
			@{@"window": @(soundId), @"frame": NSStringFromRect(soundSlot), @"visible": @YES, @"popup": @(topEdge), @"popupSpacing": @4, @"scale": @1},
			@{@"window": @(bentoId), @"frame": NSStringFromRect(ccSlot), @"visible": @YES, @"popup": @(topEdge), @"popupSpacing": @4, @"scale": @1}
		]).UTF8String);
		REQUIRE(test_pump_runloop_until(^BOOL{ return slotsAcked && latestSlots.count == 2; }, 3.0), "local slots DNC timeout");

		ctrl = [MockBannerController new]; ctrl->statusItem = soundItem;
		legacyB = [[objc_getClass("ControlCenterApp.SystemBannerWindow") alloc]
		    initWithContentRect:NSMakeRect(NSMinX(scr), NSMinY(scr), 200, 50)
		    styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO];
		[wins addObject:legacyB]; legacyB.releasedWhenClosed = NO; legacyB.level = 0; legacyB.collectionBehavior = 0;
		object_setIvar(legacyB, class_getInstanceVariable([legacyB class], "controller"), ctrl);
		placements = parsePlacements(call("verify", ""));
		[legacyB setFrame:NSMakeRect(10, 10, 200, 50) display:NO animate:NO];
		[legacyB orderFront:nil];
		checkAnchor(legacyB, soundSlot, scr, topEdge, 1, 1, "legacy SystemBannerWindow did not anchor");
		REQUIRE(legacyB.level == 101 && (legacyB.collectionBehavior & 2) == 2, "legacy visibility not enforced");
		REQUIRE(parsePlacements(call("verify", "")) == placements + 1, "legacy animate+orderFront double counted");

		REQUIRE(!strncmp(call("restore", ""), "PASS:", 5), "restore failed");
		REQUIRE(legacyB.level == 0 && legacyB.collectionBehavior == 0, "restore did not revert legacy props");
		[legacyB orderOut:nil];
		[barNew orderFront:nil]; REQUIRE(barNew.isVisible, "restore did not unhook agent"); [barNew orderOut:nil];
		st = call("verify", "");
		REQUIRE(strstr(st, "bannerHook=off,") && strstr(st, "observers=0,"), "post-restore leak");

		REQUIRE(!strncmp(call("set", dir), "PASS:", 5) && strstr(call("verify", ""), "bannerHook=on,"), "2nd set failed");
		REQUIRE(!strncmp(call("restore", ""), "PASS:", 5), "2nd restore failed");
		st = call("verify", "");
		REQUIRE(strstr(st, "bannerHook=off,") && strstr(st, "observers=0,"), "2nd restore leak");

		puts("PASS: system banner visibility, placement, fallback, and restore verified");
		rc = 0;
	} @catch (NSException *ex) {
		fprintf(stderr, "FAIL: %s\n", ex.reason.UTF8String);
	} @finally {
		if (call) call("restore", "");
		for (NSWindow *w in wins) [w orderOut:nil];
		if (soundItem) [NSStatusBar.systemStatusBar removeStatusItem:soundItem];
		if (bentoItem) [NSStatusBar.systemStatusBar removeStatusItem:bentoItem];
		if (slotsObs) [dnc removeObserver:slotsObs];
		if (trayObs) [dnc removeObserver:trayObs];
		if (MACH_PORT_VALID(recv)) mak4_status_pixels_close(recv);
		if (dir[0]) test_rmtree(dir);
	}
	return rc;
}}
