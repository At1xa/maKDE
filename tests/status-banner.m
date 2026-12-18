/* Own-process contract test for system banner placement across MenuBarAgent
 * and ControlCenter. */
#define TEST_APPKIT
#define TEST_MACH
static void require(int ok, const char *msg);
#define REQUIRE(e, m) require(!!(e), (m))
#include "helpers.h"
#import <objc/message.h>
#import <objc/runtime.h>
#include <IOSurface/IOSurfaceRef.h>
#include <dlfcn.h>
#include <mach/mach.h>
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

static void test_drain_mark_(void *ctx) { *(int *)ctx = 1; }
static int test_drain_main_queue(double timeout_s) {
	int drained = 0;
	CFAbsoluteTime deadline = CFAbsoluteTimeGetCurrent() + timeout_s;
	dispatch_async_f(dispatch_get_main_queue(), &drained, test_drain_mark_);
	while (!drained && CFAbsoluteTimeGetCurrent() < deadline)
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.01, false);
	return drained;
}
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
	Class a, c, m;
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
	if (!objc_getClass("ControlCenterApp.ModuleWindow")) {
		m = objc_allocateClassPair([NSPanel class], "ControlCenterApp.ModuleWindow", 0);
		REQUIRE(m != Nil, "register cc module window failed");
		objc_registerClassPair(m);
	}
}
static void makeInvisibleFixture(NSWindow *w) {
	w.opaque = NO;
	w.backgroundColor = NSColor.clearColor;
	w.hasShadow = NO;
	w.ignoresMouseEvents = YES;
}

/* Simulate the native monitor dismissing a module before the panel's
 * forwarded press arrives, without sending input to the desktop. */
static void orderOutDuringPress(NSWindow *window, NSPoint point) {
	Method mouse = class_getClassMethod(NSEvent.class, @selector(mouseLocation));
	Method buttons = class_getClassMethod(NSEvent.class, @selector(pressedMouseButtons));
	IMP position = imp_implementationWithBlock(^NSPoint(id obj){ (void)obj; return point; });
	IMP pressed = imp_implementationWithBlock(^NSUInteger(id obj){ (void)obj; return 1; });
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
static NSWindow *newAgentWin(NSMutableArray *all, NSRect r, NSInteger lvl, NSString *ident) {
	NSWindow *w = ((id (*)(id, SEL, NSRect))objc_msgSend)(
	    [objc_getClass("MenuBarCore.DisplayItemAppKitWindow") alloc],
	    @selector(initSwiftWithContentRect:), r);
	REQUIRE(w != nil, "alloc agent window failed");
	makeInvisibleFixture(w);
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
	CGFloat x = round(NSMidX(slot) - bw / 2.0), y = top ? yEdge - 4.0 - bh : yEdge + 4.0;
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
	Method monitor = class_getClassMethod(NSEvent.class, @selector(addGlobalMonitorForEventsMatchingMask:handler:));
	IMP nativeMonitor = method_getImplementation(monitor);

	if (argc != 2 || !getenv("MKD_PANEL_CHANNEL")) return 2;
	test_app_init(0); registerClasses(); test_mkdtemp(dir, sizeof(dir), "mkd-banner");
	screen = NSScreen.mainScreen ? NSScreen.mainScreen : NSScreen.screens.firstObject;
	REQUIRE(screen != nil, "no NSScreen");
	scr = screen.frame; topEdge = NSMaxY(scr) - panelH; botEdge = NSMinY(scr) + panelH;
	soundSlot = NSMakeRect(NSMaxX(scr) - 220, topEdge, 28, panelH);
	ccSlot = NSMakeRect(NSMaxX(scr) - 60, topEdge, 28, panelH);
	botSound = NSMakeRect(NSMaxX(scr) - 220, NSMinY(scr), 28, panelH);

	@try {
		lib = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
		REQUIRE(lib && (call = (Call)dlsym(lib, "mkd_menubar_status_call")), "runtime load failed");
		ch = @(getenv("MKD_PANEL_CHANNEL"));
		REQUIRE(mkd_status_pixels_listen([NSString stringWithFormat:@"org.makde.panel.status-pixels.%@", ch].UTF8String,
		    &recv) == KERN_SUCCESS, "pixel receiver unavailable");
		slotsNotif = [@"org.makde.panel.banner-slots." stringByAppendingString:ch];
		trayNotif = [@"org.makde.panel.tray-surfaces." stringByAppendingString:ch];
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
		REQUIRE(method_getImplementation(monitor) == nativeMonitor, "tray intercepted app-owned NSEvent monitor registration");
		REQUIRE(!barPre.isVisible && barPre.windowNumber <= 0, "pre bar not retired");
		REQUIRE(bannerPre.isVisible && bannerPre.windowNumber > 0, "pre banner retired");
		[bannerPre orderOut:nil];
		REQUIRE(!bannerPre.isVisible, "pre banner failed to dismiss");
		st = call("verify", "");
		REQUIRE(strstr(st, "bannerHook=on,") && parsePlacements(st) == 0, "post-set banner state invalid");

		barNew = newAgentWin(wins, NSMakeRect(NSMinX(scr) + 40, topEdge, 140, 24), 24, @"menu-bar-new");
		[barNew orderFront:nil]; REQUIRE(!barNew.isVisible, "level-24 ordered on orderFront");
		[barNew orderFrontRegardless]; REQUIRE(!barNew.isVisible, "level-24 ordered on orderFrontRegardless");
		[NSNotificationCenter.defaultCenter postNotificationName:NSApplicationDidChangeScreenParametersNotification object:NSApp];
		REQUIRE(test_pump_runloop_until(^BOOL{ return barNew.windowNumber <= 0; }, 1.0),
		    "screen reconfiguration kept a recreated native bar backing");
		REQUIRE(bannerPre.windowNumber > 0, "screen reconfiguration retired a system banner");
		[barNew setFrame:NSMakeRect(NSMinX(scr) + 40, topEdge, 160, 24) display:NO];
		REQUIRE(barNew.windowNumber <= 0, "setFrame:display: kept a recreated native bar backing");
		[barNew setFrame:NSMakeRect(NSMinX(scr) + 40, topEdge, 180, 24) display:NO animate:NO];
		REQUIRE(barNew.windowNumber <= 0, "setFrame:display:animate: kept a recreated native bar backing");
		REQUIRE(bannerPre.windowNumber > 0, "setFrame retired a system banner");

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

		{
			NSRect btSlot = NSMakeRect(NSMaxX(scr) - 300, topEdge, 28, panelH);
			NSRect battSlot = NSMakeRect(NSMaxX(scr) - 360, topEdge, 28, panelH);
			NSRect kbdInputSlot = NSMakeRect(NSMaxX(scr) - 420, topEdge, 28, panelH);
			NSRect dispSlot = NSMakeRect(NSMaxX(scr) - 480, topEdge, 28, panelH);
			NSRect kbdBrightSlot = NSMakeRect(NSMaxX(scr) - 540, topEdge, 28, panelH);
			NSRect focusSlot = NSMakeRect(NSMaxX(scr) - 600, topEdge, 28, panelH);
			NSRect otherSlot = NSMakeRect(NSMinX(scr) + 20, topEdge, 28, panelH);
			int pidA = getpid() + 100000, pidB = getpid() + 100001, pidC = getpid() + 100002;
			NSWindow *btB, *battB, *focB, *axB, *clearB;

			postSlots(slotsNotif, pidA, @[
				@{@"applet": @"sound", @"scene": @"com.apple.menuextra.sound", @"frame": NSStringFromRect(soundSlot), @"edge": @(topEdge), @"spacing": @4},
				@{@"applet": @"bluetooth", @"scene": @"com.apple.menuextra.bluetooth", @"frame": NSStringFromRect(btSlot), @"edge": @(topEdge), @"spacing": @4},
				@{@"applet": @"battery", @"scene": @"com.apple.menuextra.battery", @"frame": NSStringFromRect(battSlot), @"edge": @(topEdge), @"spacing": @4},
				@{@"applet": @"keyboard", @"frame": NSStringFromRect(kbdInputSlot), @"edge": @(topEdge), @"spacing": @4},
				@{@"applet": @"controlcenter", @"scene": @"com.apple.menuextra.controlcenter", @"frame": NSStringFromRect(ccSlot), @"edge": @(topEdge), @"spacing": @4}
			], &slotsAcked);
			postSlots(slotsNotif, pidB, @[
				@{@"autosave": @"Item-0", @"frame": NSStringFromRect(otherSlot), @"edge": @(topEdge), @"spacing": @4}
			], &slotsAcked);
			postSlots(slotsNotif, pidC, @[], &slotsAcked);

			[volB setFrame:NSMakeRect(NSMinX(scr) + 10, NSMinY(scr) + 10, 240, 64) display:NO];
			[volB orderFront:nil];
			checkAnchor(volB, soundSlot, scr, topEdge, 1, 1, "pidB/pidC clobbered ControlCenter sound slot");
			[volB orderOut:nil];

			btB = newAgentWin(wins, NSMakeRect(NSMinX(scr), NSMinY(scr), 220, 64), 101, @"accessory-system-banner-airpods");
			battB = newAgentWin(wins, NSMakeRect(NSMinX(scr), NSMinY(scr), 220, 64), 101, @"low-battery-system-banner");
			[btB orderFront:nil];
			checkAnchor(btB, btSlot, scr, topEdge, 1, 1, "accessory banner not anchored below bluetooth slot");
			[battB orderFront:nil];
			checkAnchor(battB, battSlot, scr, topEdge, 1, 1, "low-battery banner not anchored below battery slot");
			[kbdB setFrame:NSMakeRect(NSMinX(scr), NSMinY(scr), 220, 52) display:NO];
			[kbdB orderFront:nil];
			checkAnchor(kbdB, ccSlot, scr, topEdge, 1, 1, "keyboard-brightness hijacked by input keyboard slot");
			[btB orderOut:nil]; [battB orderOut:nil]; [kbdB orderOut:nil];

			postSlots(slotsNotif, pidA, @[
				@{@"scene": @"com.apple.menuextra.display", @"frame": NSStringFromRect(dispSlot), @"edge": @(topEdge), @"spacing": @4},
				@{@"scene": @"com.apple.menuextra.keyboard-brightness", @"frame": NSStringFromRect(kbdBrightSlot), @"edge": @(topEdge), @"spacing": @4},
				@{@"scene": @"com.apple.menuextra.focusmode", @"frame": NSStringFromRect(focusSlot), @"edge": @(topEdge), @"spacing": @4},
				@{@"applet": @"sound", @"scene": @"com.apple.menuextra.sound", @"frame": NSStringFromRect(soundSlot), @"edge": @(topEdge), @"spacing": @4},
				@{@"applet": @"controlcenter", @"scene": @"com.apple.menuextra.controlcenter", @"frame": NSStringFromRect(ccSlot), @"edge": @(topEdge), @"spacing": @4}
			], &slotsAcked);

			[brightB setFrame:NSMakeRect(NSMinX(scr), NSMinY(scr), 220, 56) display:NO];
			[brightB orderFront:nil];
			checkAnchor(brightB, dispSlot, scr, topEdge, 1, 1, "display banner not anchored below display scene");
			[kbdB setFrame:NSMakeRect(NSMinX(scr), NSMinY(scr), 220, 52) display:NO];
			[kbdB orderFront:nil];
			checkAnchor(kbdB, kbdBrightSlot, scr, topEdge, 1, 1, "keyboard-brightness banner not anchored below keyboard-brightness scene");
			focB = newAgentWin(wins, NSMakeRect(NSMinX(scr), NSMinY(scr), 220, 52), 101, @"focus-system-banner");
			[focB orderFront:nil];
			checkAnchor(focB, focusSlot, scr, topEdge, 1, 1, "focus banner not anchored below focusmode scene");
			[brightB orderOut:nil]; [kbdB orderOut:nil]; [focB orderOut:nil];

			axB = newAgentWin(wins, NSMakeRect(NSMinX(scr) + 12, NSMinY(scr) + 12, 240, 64), 0, nil);
			axB.identifier = @"_NS:42";
			axB.accessibilityIdentifier = @"volume-system-banner";
			[axB orderFront:nil];
			checkAnchor(axB, soundSlot, scr, topEdge, 1, 1, "accessibilityIdentifier shadowed by generic identifier");
			[axB orderOut:nil];

			postSlots(slotsNotif, pidB, @[], &slotsAcked);
			[volB setFrame:NSMakeRect(NSMinX(scr) + 14, NSMinY(scr) + 14, 240, 64) display:NO];
			[volB orderFront:nil];
			checkAnchor(volB, soundSlot, scr, topEdge, 1, 1, "clearing pidB removed pidA slots");
			[volB orderOut:nil];

			{
				NSRect sSlot = NSMakeRect(NSMaxX(scr) - 246, topEdge, 30, panelH);
				NSRect bSlot = NSMakeRect(NSMaxX(scr) - 186, topEdge, 30, panelH);
				NSRect cSlot = NSMakeRect(NSMaxX(scr) - 124, topEdge, 22, panelH);
				NSRect sbSlot = NSMakeRect(NSMaxX(scr) - 246, NSMinY(scr), 30, panelH);
				NSWindow *vol367, *bat367, *cc367;
				CGFloat topY = topEdge - 8.0 + 9.5 - 151.0;
				CGFloat volX = round(NSMidX(sSlot) - 153.0) - 30.5;
				CGFloat batX = round(NSMidX(bSlot) - 153.0) - 30.5;
				CGFloat ccX = NSMaxX(scr) - 8.0 - 306.0 - 30.5;

				postSlots(slotsNotif, pidA, @[
					@{@"applet": @"sound", @"scene": @"com.apple.menuextra.sound", @"frame": NSStringFromRect(sSlot), @"edge": @(topEdge), @"spacing": @8},
					@{@"applet": @"battery", @"scene": @"com.apple.menuextra.battery", @"frame": NSStringFromRect(bSlot), @"edge": @(topEdge), @"spacing": @8},
					@{@"applet": @"controlcenter", @"scene": @"com.apple.menuextra.controlcenter", @"frame": NSStringFromRect(cSlot), @"edge": @(topEdge), @"spacing": @8}
				], &slotsAcked);

				vol367 = newAgentWin(wins, NSMakeRect(NSMinX(scr), NSMinY(scr), 367, 151), 101, @"volume-system-banner");
				bat367 = newAgentWin(wins, NSMakeRect(NSMinX(scr), NSMinY(scr), 367, 151), 101, @"low-battery-system-banner");
				cc367 = newAgentWin(wins, NSMakeRect(NSMinX(scr), NSMinY(scr), 367, 151), 101, @"display-brightness-system-banner");
				[vol367 orderFront:nil];
				[bat367 orderFront:nil];
				[cc367 orderFront:nil];
				REQUIRE(fabs(vol367.frame.origin.x - volX) < 0.6 && fabs(vol367.frame.origin.y - topY) < 0.6,
				    "367x151 sound banner margin mismatch");
				REQUIRE(fabs(bat367.frame.origin.x - batX) < 0.6 && fabs(bat367.frame.origin.y - topY) < 0.6,
				    "367x151 battery banner margin or right clamp mismatch");
				REQUIRE(fabs(cc367.frame.origin.x - ccX) < 0.6 && fabs(cc367.frame.origin.y - topY) < 0.6,
				    "367x151 controlcenter banner clamp mismatch");
				REQUIRE(vol367.frame.origin.x < bat367.frame.origin.x &&
				    bat367.frame.origin.x < cc367.frame.origin.x,
				    "367x151 battery banner collapsed onto controlcenter clamp");
				[vol367 orderOut:nil]; [bat367 orderOut:nil]; [cc367 orderOut:nil];

				placements = parsePlacements(call("verify", ""));
				[vol367 setFrame:NSMakeRect(NSMinX(scr) + 10, NSMinY(scr) + 10, 367, 151) display:NO];
				[vol367 orderFront:nil];
				REQUIRE(fabs(vol367.frame.origin.x - volX) < 0.6 && fabs(vol367.frame.origin.y - topY) < 0.6,
				    "367x151 updated sound banner margin mismatch");
				REQUIRE(parsePlacements(call("verify", "")) == placements + 1,
				    "367x151 setFrame + orderFront double counted");
				[vol367 orderOut:nil];

				postSlots(slotsNotif, pidA, @[
					@{@"applet": @"sound", @"scene": @"com.apple.menuextra.sound", @"frame": NSStringFromRect(sbSlot), @"edge": @(botEdge), @"spacing": @8}
				], &slotsAcked);
				[vol367 setFrame:NSMakeRect(NSMinX(scr), NSMinY(scr), 367, 151) display:NO];
				[vol367 orderFront:nil];
				REQUIRE(fabs(vol367.frame.origin.x - volX) < 0.6 &&
				    fabs(vol367.frame.origin.y - (botEdge + 8.0 - 75.5)) < 0.6,
				    "367x151 bottom banner margin mismatch");
				[vol367 orderOut:nil];

				[vol367 setFrame:NSMakeRect(NSMinX(scr), NSMinY(scr), 367, 169) display:NO];
				[vol367 orderFront:nil];
				REQUIRE(fabs(vol367.frame.origin.x - volX) < 0.6 &&
				    fabs(vol367.frame.origin.y - (botEdge + 8.0 - 75.5)) < 0.6,
				    "367x169 bottom volume banner margin mismatch");
				[vol367 orderOut:nil];

				postSlots(slotsNotif, pidA, @[
					@{@"applet": @"sound", @"scene": @"com.apple.menuextra.sound", @"frame": NSStringFromRect(sSlot), @"edge": @(topEdge), @"spacing": @8}
				], &slotsAcked);
				[vol367 setFrame:NSMakeRect(NSMinX(scr), NSMinY(scr), 367, 169) display:NO];
				[vol367 orderFront:nil];
				REQUIRE(fabs(vol367.frame.origin.x - volX) < 0.6 &&
				    fabs(vol367.frame.origin.y - (topEdge - 8.0 + 9.5 - 169.0)) < 0.6,
				    "367x169 top volume banner margin mismatch");
				[vol367 orderOut:nil];
			}

			postSlots(slotsNotif, pidA, @[], &slotsAcked);
			placements = parsePlacements(call("verify", ""));
			clearB = newAgentWin(wins, NSMakeRect(NSMinX(scr) + 15, NSMinY(scr) + 15, 240, 64), 101, @"volume-system-banner");
			[clearB orderFront:nil];
			REQUIRE(clearB.isVisible && fabs(clearB.frame.origin.x - (NSMinX(scr) + 15)) < 1.0 &&
			    parsePlacements(call("verify", "")) == placements, "clearing pidA did not remove pidA slots");
			[clearB orderOut:nil];
		}

		soundItem = [NSStatusBar.systemStatusBar statusItemWithLength:28];
		soundItem.button.title = @"Vol";
		objc_setAssociatedObject(soundItem.button, sel_registerName("mkdTrayApplet"), @"sound", OBJC_ASSOCIATION_RETAIN_NONATOMIC);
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
			@{@"window": @(soundId), @"frame": NSStringFromRect(botSound), @"visible": @NO, @"popup": @(NSMinY(scr)), @"popupSpacing": @8, @"scale": @1},
			@{@"window": @(bentoId), @"frame": NSStringFromRect(NSZeroRect), @"visible": @NO, @"scale": @1}
		]).UTF8String);
		REQUIRE(test_pump_runloop_until(^BOOL{ return slotsAcked && latestSlots.count == 1; }, 3.0),
		    "hidden fullscreen banner slot not published or zero-rect slot not cleared");
		REQUIRE(fabs([latestSlots.firstObject[@"edge"] doubleValue] - NSMinY(scr)) < 0.6,
		    "hidden fullscreen banner slot edge mismatch");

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
		[wins addObject:legacyB]; makeInvisibleFixture(legacyB); legacyB.releasedWhenClosed = NO; legacyB.level = 0; legacyB.collectionBehavior = 0;
		object_setIvar(legacyB, class_getInstanceVariable([legacyB class], "controller"), ctrl);
		placements = parsePlacements(call("verify", ""));
		[legacyB setFrame:NSMakeRect(10, 10, 200, 50) display:NO animate:NO];
		[legacyB orderFront:nil];
		checkAnchor(legacyB, soundSlot, scr, topEdge, 1, 1, "legacy SystemBannerWindow did not anchor");
		REQUIRE(legacyB.level == 101 && (legacyB.collectionBehavior & 2) == 2, "legacy visibility not enforced");
		REQUIRE(parsePlacements(call("verify", "")) == placements + 1, "legacy animate+orderFront double counted");

		{
			NSWindow *modW, *next;
			NSView *sub;
			NSRect settledFrame;
			call("remote-ax", [NSString stringWithFormat:@"%llu", bentoId].UTF8String);
			modW = [[objc_getClass("ControlCenterApp.ModuleWindow") alloc]
			    initWithContentRect:NSMakeRect(NSMinX(ccSlot), NSMinY(ccSlot) - 200, 200, 200)
			    styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO];
			[wins addObject:modW]; makeInvisibleFixture(modW); modW.releasedWhenClosed = NO;
			modW.level = NSStatusWindowLevel;
			sub = [[NSView alloc] initWithFrame:NSMakeRect(4, 4, 192, 106)];
			[modW.contentView addSubview:sub];
			[modW orderFront:nil];
			REQUIRE(modW.alphaValue == 0.0, "unsettled ModuleWindow was not held invisible");
			sub.frame = NSMakeRect(4, 4, 192, 192);
			REQUIRE(test_pump_runloop_until(^BOOL{ return modW.alphaValue >= 0.99; }, 1.0),
			    "settled ModuleWindow did not reveal");
			REQUIRE(modW.alphaValue == 1.0 && fabs(NSMaxY(modW.frame) - (topEdge - 4.0 + 4.0)) <= 1.0,
			    "settled ModuleWindow placed at wrong vertical anchor");
			settledFrame = modW.frame;
			[sub setHidden:YES];
			[modW setFrameTopLeftPoint:NSMakePoint(10, 10)];
			REQUIRE(NSEqualRects(modW.frame, settledFrame),
			    "closing unsettled ModuleWindow jumped on teardown");
			[sub setHidden:NO];
			orderOutDuringPress(modW, NSMakePoint(NSMidX(soundSlot), NSMidY(soundSlot)));
			REQUIRE(modW.visible, "native monitor closed module before forwarded tray press");
			call("remote-ax", [NSString stringWithFormat:@"%llu", soundId].UTF8String);
			[modW orderOut:nil];
			REQUIRE(modW.visible, "tray switch hid the old module before replacement");
			next = [[modW.class alloc] initWithContentRect:NSMakeRect(NSMinX(soundSlot), NSMinY(soundSlot) - 200, 200, 200)
			    styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO];
			[wins addObject:next]; makeInvisibleFixture(next); next.releasedWhenClosed = NO;
			sub = [[NSView alloc] initWithFrame:NSMakeRect(4, 4, 192, 106)];
			[next.contentView addSubview:sub];
			[next orderFront:nil];
			REQUIRE(modW.visible && next.alphaValue == 0, "unsettled module released its predecessor");
			sub.frame = NSMakeRect(4, 4, 192, 192);
			REQUIRE(test_pump_runloop_until(^BOOL{ return next.visible && next.alphaValue >= 0.99 && !modW.visible; }, 1.0),
			    "settled module did not replace the old module");
			call("remote-ax", [NSString stringWithFormat:@"%llu", bentoId].UTF8String);
			[next close];
			REQUIRE(next.visible, "native close bypassed the tray switch");
			[modW orderFront:nil];
			REQUIRE(!next.visible && modW.visible && modW.alphaValue >= 0.99,
			    "settled module did not release a deferred close");
			orderOutDuringPress(modW, NSMakePoint(NSMidX(ccSlot), NSMidY(ccSlot)));
			REQUIRE(!modW.visible, "same-item dismissal was deferred");
			call("remote-ax", [NSString stringWithFormat:@"%llu", bentoId].UTF8String);
			[modW orderFront:nil];
			orderOutDuringPress(modW, NSMakePoint(NSMidX(scr), NSMidY(scr)));
			REQUIRE(!modW.visible, "outside dismissal was deferred");
			call("remote-ax", [NSString stringWithFormat:@"%llu", bentoId].UTF8String);
			[modW orderFront:nil];
			orderOutDuringPress(modW, NSMakePoint(NSMinX(soundSlot) - 16, NSMidY(soundSlot)));
			REQUIRE(modW.visible, "foreign tray press lost its predecessor");
			call("remote-popup-close", "");
			REQUIRE(!modW.visible, "panel acknowledgement left the old module visible");
			call("remote-ax", [NSString stringWithFormat:@"%llu", bentoId].UTF8String);
			[modW orderFront:nil];
			call("remote-ax", [NSString stringWithFormat:@"%llu", soundId].UTF8String);
			[modW orderOut:nil];
			REQUIRE(modW.visible && test_pump_runloop_until(^BOOL{ return !modW.visible; }, 1.0),
			    "failed tray switch did not release the old module on timeout");
			[next orderFront:nil];
			call("remote-ax", [NSString stringWithFormat:@"%llu", bentoId].UTF8String);
			[next orderOut:nil];
			[next orderFront:nil];
			REQUIRE(next.visible && next.alphaValue >= 0.99,
			    "reused window disappeared during a tray switch");
			call("remote-ax", [NSString stringWithFormat:@"%llu", soundId].UTF8String);
			[next close];
			REQUIRE(next.visible, "reused module lost the next switch");
			REQUIRE(!strncmp(call("restore", ""), "PASS:", 5), "restore failed");
			REQUIRE(!next.visible, "restore leaked a pending module close");
		}

		REQUIRE(legacyB.level == 0 && legacyB.collectionBehavior == 0, "restore did not revert legacy props");
		[legacyB orderOut:nil];
		[barNew orderFront:nil]; REQUIRE(barNew.isVisible, "restore did not unhook agent"); [barNew orderOut:nil];
		st = call("verify", "");
		REQUIRE(strstr(st, "bannerHook=off,") && strstr(st, "observers=0,"), "post-restore leak");

		REQUIRE(!strncmp(call("set", dir), "PASS:", 5) && strstr(call("verify", ""), "bannerHook=on,"), "2nd set failed");
		REQUIRE(method_getImplementation(monitor) == nativeMonitor, "reloaded tray intercepted native event monitors");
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
		if (MACH_PORT_VALID(recv)) mkd_status_pixels_close(recv);
		if (dir[0]) test_rmtree(dir);
	}
	return rc;
}}
