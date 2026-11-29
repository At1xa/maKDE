#import <AppKit/AppKit.h>
#import <CoreFoundation/CoreFoundation.h>
#import <CoreGraphics/CoreGraphics.h>
#include <stdint.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>

#include "../src/dock/app-menu.h"
#include "../src/panel/app-windows.h"
#import "../src/panel/dock-items.h"
#import "../src/panel/dock-options.h"
#include "../src/panel/dock-spaces.h"
#include "check.h"

@interface DockMenuTestModel : MAK4DockItems
@property(nonatomic, copy) NSDictionary *prefs, *appMenusByPID, *windowsByPID, *recentsByBundle, *pluginsByPath, *spaceBindings;
@property(nonatomic, copy) NSArray *apps, *lastSpaceBindingPIDs, *lastHideOthersKeep;
@property(nonatomic, copy) NSSet *unresponsivePIDs, *loginPaths;
@property(nonatomic, strong) NSArray *managedSpaces;
@property(nonatomic, assign) NSEventModifierFlags modFlags;
@property(nonatomic, assign) NSUInteger visibleOtherApps;
@property(nonatomic, assign) pid_t lastAppMenuPID, lastFocusedPID, lastRelaunchPID, lastForceQuitPID, lastExposePID;
@property(nonatomic, assign) uint32_t lastAppMenuCommand, lastAppMenuModifiers, lastFocusedWID;
@property(nonatomic, assign) uint64_t lastAppMenuTag;
@property(nonatomic, assign) int32_t lastAppMenuDisplay;
@property(nonatomic, copy) NSString *lastAppMenuTitle, *lastOtherKey, *lastSpaceBindingUUID, *lastSpaceBindingBundle;
@property(nonatomic, strong) NSNumber *lastOtherValue;
@property(nonatomic, strong) NSURL *lastOtherURL, *lastRemovedOtherURL, *lastKeptURL, *lastLoginURL, *lastRevealedURL;
@property(nonatomic, assign) BOOL lastKeptFlag, lastLoginFlag;
@end

@implementation DockMenuTestModel
- (NSDictionary *)readPreferences { return _prefs ?: @{}; }
- (NSArray *)runningApplications { return _apps ?: @[]; }
- (NSArray *)appMenuEntriesForPID:(pid_t)p { return _appMenusByPID[@(p)]; }
- (NSArray<NSDictionary *> *)fallbackWindowsForPID:(pid_t)p active:(BOOL)a { (void)a; return _windowsByPID[@(p)] ?: @[]; }
- (BOOL)isPIDUnresponsive:(pid_t)p { return [_unresponsivePIDs containsObject:@(p)]; }
- (NSArray<NSURL *> *)recentDocumentsForBundle:(NSString *)b { return _recentsByBundle[b] ?: @[]; }
- (NSArray<NSMenuItem *> *)pluginItemsForURL:(NSURL *)a { return a.path ? (_pluginsByPath[a.path] ?: @[]) : @[]; }
- (BOOL)opensAtLoginForURL:(NSURL *)a { return a.path && [_loginPaths containsObject:a.path]; }
- (CFArrayRef)copyManagedDisplaySpaces { return _managedSpaces ? CFBridgingRetain(_managedSpaces) : NULL; }
- (NSString *)spaceBindingForBundle:(NSString *)b { return _spaceBindings[b]; }
- (NSEventModifierFlags)currentModifierFlags { return _modFlags; }
- (NSUInteger)visibleOtherApplicationCountForItem:(NSDictionary *)i { (void)i; return _visibleOtherApps; }
- (void)performAppMenuPID:(pid_t)p command:(uint32_t)c tag:(uint64_t)t modifiers:(uint32_t)m display:(int32_t)d title:(NSString *)ti {
	_lastAppMenuPID = p; _lastAppMenuCommand = c; _lastAppMenuTag = t; _lastAppMenuModifiers = m; _lastAppMenuDisplay = d; _lastAppMenuTitle = ti;
}
- (void)focusWindowPID:(pid_t)p wid:(uint32_t)w { _lastFocusedPID = p; _lastFocusedWID = w; }
- (void)setOtherOption:(NSString *)k value:(NSNumber *)v forURL:(NSURL *)u { _lastOtherKey = k; _lastOtherValue = v; _lastOtherURL = u; }
- (void)removeOtherURL:(NSURL *)u { _lastRemovedOtherURL = u; }
- (void)setSpaceBinding:(NSString *)u forBundle:(NSString *)b pids:(NSArray<NSNumber *> *)p { _lastSpaceBindingUUID = u; _lastSpaceBindingBundle = b; _lastSpaceBindingPIDs = p; }
- (void)setKept:(BOOL)k forURL:(NSURL *)a bundle:(NSString *)b label:(NSString *)l { (void)b; (void)l; _lastKeptFlag = k; _lastKeptURL = a; }
- (void)setOpensAtLogin:(BOOL)on forURL:(NSURL *)a { _lastLoginFlag = on; _lastLoginURL = a; }
- (void)hideOthersKeepingPIDs:(NSArray<NSNumber *> *)p { _lastHideOthersKeep = p; }
- (void)relaunchFinderPID:(pid_t)p { _lastRelaunchPID = p; }
- (void)forceQuitPID:(pid_t)p { _lastForceQuitPID = p; }
- (void)showAllWindowsForApp:(NSRunningApplication *)a { _lastExposePID = a.processIdentifier; }
- (void)revealURL:(NSURL *)u { _lastRevealedURL = u; }
@end

static void invoke(NSMenuItem *it) {
	void (*fn)(id, SEL, id);
	if (!it || !it.target || !it.action) return;
	fn = (void (*)(id, SEL, id))[it.target methodForSelector:it.action];
	fn(it.target, it.action, it);
}
static NSMenuItem *mi(NSMenu *m, NSString *t) { return [m itemWithTitle:t]; }
static NSDictionary *mkSp(NSString *u, int t, uint64_t sid) { return @{@"uuid": u, @"type": @(t), @"id64": @(sid)}; }
static NSDictionary *mkDisp(NSDictionary *cur, NSArray *sp) { return @{@"Current Space": cur, @"Spaces": sp}; }
static NSDictionary *mkApp(pid_t pid, NSString *lbl, NSString *bid, NSString *url, BOOL act, BOOL hid) {
	NSMutableDictionary *d = [@{@"pid": @(pid), @"label": lbl, @"bundleIdentifier": bid, @"active": @(act), @"hidden": @(hid)} mutableCopy];
	if (url) d[@"url"] = url;
	return d;
}
static NSData *sampleTIFF(void) {
	return [[[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL pixelsWide:8 pixelsHigh:8 bitsPerSample:8 samplesPerPixel:4
	    hasAlpha:YES isPlanar:NO colorSpaceName:NSDeviceRGBColorSpace bytesPerRow:32 bitsPerPixel:32] TIFFRepresentation];
}
static CFStringRef test_title(uint32_t w, void *ctx) { NSString *t = ((__bridge NSDictionary *)ctx)[@(w)]; return t ? CFBridgingRetain(t) : NULL; }
static uint64_t test_space(uint32_t w, void *ctx) { return [((__bridge NSDictionary *)ctx)[@(w)] unsignedLongLongValue]; }
static NSDictionary *cgW(pid_t pid, int lyr, int wid, NSString *name, BOOL on, int w, int h) {
	NSMutableDictionary *d = [@{(id)kCGWindowOwnerPID: @(pid), (id)kCGWindowLayer: @(lyr), (id)kCGWindowNumber: @(wid),
	    (id)kCGWindowIsOnscreen: @(on), (id)kCGWindowBounds: @{@"X": @0, @"Y": @0, @"Width": @(w), @"Height": @(h)}} mutableCopy];
	if (name) d[(id)kCGWindowName] = name;
	return d;
}

static void test_app_menu_c_helpers(void) {
	static const struct { uint64_t s, a, b, exp; const char *m; } sl[4] = {
		{ 0x110000000ULL, 0x10000000ULL, 0x20000000ULL, 0x120000000ULL, "positive ASLR slide delta" },
		{ 0x120000000ULL, 0x20000000ULL, 0x10000000ULL, 0x110000000ULL, "negative ASLR slide delta" },
		{ 0x123450000ULL, 0x4000ULL, 0x4000ULL, 0x123450000ULL, "equal ASLR slide keeps address" },
		{ 0, 0x1000ULL, 0x2000ULL, 0, "zero slot stays zero" }
	};
	static const struct { uint32_t d; unsigned long long f; const char *m; } md[7] = {
		{ 0x0u, 0, "dynamic 0 decodes to 0" }, { 0x1u, NSEventModifierFlagOption, "dynamic 0x1 decodes Option" },
		{ 0x2u, NSEventModifierFlagCommand, "dynamic 0x2 decodes Command" }, { 0x4u, NSEventModifierFlagControl, "dynamic 0x4 decodes Control" },
		{ 0x8u, NSEventModifierFlagShift, "dynamic 0x8 decodes Shift" },
		{ 0x9u, NSEventModifierFlagOption | NSEventModifierFlagShift, "dynamic 0x9 decodes Option|Shift" },
		{ 0x3u, NSEventModifierFlagOption | NSEventModifierFlagCommand, "dynamic 0x3 decodes Option|Command" }
	};
	size_t i;

	check_section("app-menu C99 helpers");
	for (i = 0; i < 4; i++) check_equal_ull(mak4_app_menu_adjust_slot(sl[i].s, sl[i].a, sl[i].b), sl[i].exp, sl[i].m);
	for (i = 0; i < 7; i++) check_equal_ull(mak4_app_menu_decode_dynamic_modifiers(md[i].d), md[i].f, md[i].m);
}

static void test_window_and_space_c_helpers(void) {
	NSArray *cg = @[cgW(200, 0, 10, @"Other", YES, 400, 300), cgW(100, 3, 11, @"Float", YES, 400, 300),
		cgW(100, 0, 12, @"Zero", YES, 0, 300), cgW(100, 0, 13, @"ActiveDoc", YES, 800, 600),
		cgW(100, 0, 14, @"OtherSpaceDoc", NO, 800, 600), cgW(100, 0, 15, nil, NO, 800, 600), cgW(100, 0, 16, nil, NO, 800, 600)];
	NSDictionary *spaces = @{@13: @101, @14: @102}, *ws;
	struct mak4_app_window out[8];
	NSArray *oneSp = @[mkDisp(mkSp(@"S1", 0, 1), @[mkSp(@"S1", 0, 1), mkSp(@"FS1", 4, 2)])];
	NSArray *twoSp = @[mkDisp(mkSp(@"S1", 0, 11), @[mkSp(@"S1", 0, 11), mkSp(@"S2", 0, 12)])];
	NSArray *twoD = @[mkDisp(mkSp(@"D1S1", 0, 21), @[mkSp(@"D1S1", 0, 21)]), mkDisp(mkSp(@"D2S1", 0, 31), @[mkSp(@"D2S1", 0, 31)])];
	struct mak4_space_choice ch[16];
	int vis = 1;
	size_t n, m;
	NSURL *dirA = [NSURL fileURLWithPath:@"/tmp/dirA"], *dirB = [NSURL fileURLWithPath:@"/tmp/dirB"];
	NSArray *rows = @[
		@{@"tile-type": @"directory-tile", @"tile-data": @{@"file-data": @{@"_CFURLString": dirA.absoluteString}, @"arrangement": @1}},
		@{@"tile-type": @"directory-tile", @"tile-data": @{@"file-data": @{@"_CFURLString": dirB.absoluteString}, @"displayas": @0}}
	], *upd, *rem;

	check_section("app-windows & dock-spaces C99 helpers");
	n = mak4_app_windows_from_cg(100, (__bridge CFArrayRef)cg, test_title, NULL, (__bridge void *)@{@15: @"MinimizedDoc"}, out, 8);
	check_equal_ull(n, 3, "only PID 100, layer 0, sized, titled windows kept");
	n = mak4_app_windows_from_cg(100, (__bridge CFArrayRef)@[cgW(100, 0, 13, @"ActiveDoc", YES, 800, 600),
	    cgW(100, 0, 14, @"OtherSpaceDoc", NO, 800, 600), cgW(100, 0, 15, @"MinimizedDoc", NO, 800, 600)],
	    NULL, test_space, (__bridge void *)spaces, out, 2);
	check_equal_ull(n, 3, "reports total matched windows beyond cap");
	check_that(out[0].wid == 13 && out[0].active == 1 && !out[0].minimized && out[0].space_id == 101 && !strcmp(out[0].title, "ActiveDoc"), "onscreen window marked active with space ID");
	check_that(out[1].wid == 14 && !out[1].active && !out[1].minimized && out[1].space_id == 102, "offscreen window with space ID is not marked minimized");
	n = mak4_app_windows_from_cg(100, (__bridge CFArrayRef)@[cgW(100, 0, 15, @"MinimizedDoc", NO, 800, 600)], NULL, test_space, (__bridge void *)spaces, out, 4);
	check_that(n == 1 && out[0].minimized == 1 && !out[0].active, "offscreen window with space 0 is marked minimized");

	m = mak4_dock_space_menu_build((__bridge CFArrayRef)oneSp, NULL, ch, 16, &vis);
	check_that(!vis && !m, "single display with 1 user space (+ fullscreen tile) hides Assign To");
	m = mak4_dock_space_menu_build((__bridge CFArrayRef)twoSp, CFSTR("S1"), ch, 16, &vis);
	check_that(vis == 1 && m == 3, "1 display with 2 user spaces builds All/This/None");
	check_that(ch[0].kind == MAK4_SPACE_CHOICE_ALL && !strcmp(ch[0].title, "All Desktops") && !ch[0].checked, "All Desktops unchecked when S1 bound");
	check_that(ch[1].kind == MAK4_SPACE_CHOICE_THIS_DESKTOP && !strcmp(ch[1].title, "This Desktop") && ch[1].checked, "This Desktop checked for S1");
	check_that(ch[2].kind == MAK4_SPACE_CHOICE_NONE && !strcmp(ch[2].title, "None") && !ch[2].checked, "None unchecked when S1 bound");
	m = mak4_dock_space_menu_build((__bridge CFArrayRef)twoSp, CFSTR("S2"), ch, 16, &vis);
	check_that(m == 4 && ch[2].kind == MAK4_SPACE_CHOICE_OTHER_DESKTOP && !strcmp(ch[2].title, "Desktop 2") && ch[2].checked, "non-current bound user space adds checked Desktop 2");
	m = mak4_dock_space_menu_build((__bridge CFArrayRef)twoSp, NULL, ch, 16, &vis); check_that(m == 3 && ch[2].checked == 1, "NULL binding checks None");
	m = mak4_dock_space_menu_build((__bridge CFArrayRef)twoD, CFSTR("D2S1"), ch, 16, &vis);
	check_that(vis == 1 && m == 4 && !strcmp(ch[1].title, "Desktop on Display 1") && !strcmp(ch[2].title, "Desktop on Display 2") && ch[2].checked == 1, "multi-display uses Desktop on Display N labels");
	ws = CFBridgingRelease(mak4_dock_ws_bindings_build((__bridge CFDictionaryRef)@{@"com.a": @"AllSpaces", @"com.b": @"S2", @"com.c": @"MISSING"}, (__bridge CFArrayRef)twoSp));
	check_that([ws[@"com.a"] isEqual:@"Sticky"] && [ws[@"com.b"] isEqual:@12] && !ws[@"com.c"], "WS bindings map AllSpaces->Sticky, UUID->id64, skip unknown");

	upd = mak4_dock_update_other_rows(rows, dirA, @"showas", @3, 0); rem = mak4_dock_update_other_rows(rows, dirA, nil, nil, 1);
	check_that(upd.count == 2 && [upd[0][@"tile-data"][@"showas"] isEqual:@3] && [upd[0][@"tile-data"][@"arrangement"] isEqual:@1] && [upd[1][@"tile-data"][@"displayas"] isEqual:@0],
	    "mak4_dock_update_other_rows updates matching row only");
	check_that(rem.count == 1 && [rem[0][@"tile-data"][@"file-data"][@"_CFURLString"] isEqual:dirB.absoluteString], "mak4_dock_update_other_rows removes matching row");
}

static void test_copy_app_menu_decoding_and_dispatch(void) {
	DockMenuTestModel *m = [DockMenuTestModel new];
	NSArray *entries = @[
		@{@"separator": @YES}, @{@"header": @YES, @"name": @"SectionHdr", @"indent": @1},
		@{@"name": @"DashItem", @"command": @2, @"tag": @10, @"mark": @1}, @{@"name": @"CheckedItem", @"command": @2, @"tag": @11, @"mark": @2},
		@{@"name": @"MinimizedItem", @"command": @1, @"tag": @12, @"mark": @3}, @{@"name": @"EditedItem", @"command": @2, @"tag": @13, @"mark": @4},
		@{@"name": @"UnicodeCheck", @"command": @2, @"tag": @14, @"mark": @"\u2713"}, @{@"name": @"DisabledItem", @"command": @2, @"tag": @15, @"enabled": @NO, @"indent": @2},
		@{@"name": @"ParentNoClick", @"command": @2, @"tag": @16, @"sub": @[@{@"name": @"SubLeaf", @"command": @2, @"tag": @17}]},
		@{@"name": @"ParentClickable", @"command": @2, @"tag": @18, @"parent-selectable": @YES, @"sub": @[@{@"name": @"SubLeaf2", @"command": @2, @"tag": @19}]},
		@{@"name": @"DynBase", @"command": @2, @"tag": @20, @"dynamic": @0, @"dynamic-break": @YES}, @{@"name": @"DynOpt", @"command": @2, @"tag": @21, @"dynamic": @1},
		@{@"name": @"DynCmd", @"command": @2, @"tag": @22, @"dynamic": @2}, @{@"name": @"AfterBreak", @"command": @2, @"tag": @23, @"dynamic": @1, @"dynamic-break": @YES},
		@{@"name": @"SuppressedIcon", @"command": @2, @"tag": @24, @"system-icon": @0x6777696e, @"icon-enabled": @NO},
		@{@"name": @"FlatIconItem", @"command": @2, @"tag": @25, @"flat-icon": sampleTIFF()}, @{@"name": @"SysIconItem", @"command": @2, @"tag": @26, @"system-icon": @0x6777696e}
	];
	NSMenu *menu, *opts, *sub;
	NSMenuItem *it;
	NSURL *d1 = [NSURL fileURLWithPath:@"/tmp/DocOne.txt"], *d2 = [NSURL fileURLWithPath:@"/tmp/DocTwo.txt"], *appURL = [NSURL fileURLWithPath:@"/Applications/TestApp.app"];
	struct { __unsafe_unretained NSString *t; NSControlStateValue st; BOOL mix; const char *m; } mks[5] = {
		{ @"DashItem", NSControlStateValueMixed, NO, "mark 1 sets mixed dash" }, { @"CheckedItem", NSControlStateValueOn, NO, "mark 2 sets checkmark" },
		{ @"MinimizedItem", NSControlStateValueMixed, YES, "mark 3 sets minimized diamond" }, { @"EditedItem", NSControlStateValueMixed, YES, "mark 4 sets edited bullet" },
		{ @"UnicodeCheck", NSControlStateValueOn, NO, "unicode checkmark string sets On" }
	};
	struct { __unsafe_unretained NSString *t; BOOL alt; NSEventModifierFlags mask; const char *m; } dyns[4] = {
		{ @"DynBase", NO, 0, "dynamic base not alternate with 0 modifiers" }, { @"DynOpt", YES, NSEventModifierFlagOption, "dynamic 1 inside group becomes Option alternate" },
		{ @"DynCmd", YES, NSEventModifierFlagCommand, "dynamic 2 inside group becomes Command alternate" },
		{ @"AfterBreak", NO, 0, "dynamic-break starts a new primary item even when dynamic != 0" }
	};
	size_t i;

	check_section("Running app full CopyAppMenu decoding & standard menu");
	m.apps = @[mkApp(555, @"TestApp", @"com.example.testapp", appURL.absoluteString, YES, NO)];
	m.appMenusByPID = @{@555: entries}; m.windowsByPID = @{@555: @[@{@"wid": @999, @"title": @"ShouldNotAppear"}]};
	m.recentsByBundle = @{@"com.example.testapp": @[d1, d2]}; m.loginPaths = [NSSet setWithObject:appURL.path];
	m.managedSpaces = @[mkDisp(mkSp(@"SP-CUR", 0, 10), @[mkSp(@"SP-CUR", 0, 10), mkSp(@"SP-2", 0, 11)])];
	m.spaceBindings = @{@"com.example.testapp": @"AllSpaces"}; m.visibleOtherApps = 2; [m refresh];
	menu = [m contextMenuForItem:appURL.absoluteString displayID:42];
	check_that(menu != nil, "context menu created");
	check_that(!mi(menu, @"ShouldNotAppear"), "fallback windows suppressed when CopyAppMenu has command == 1");
	check_that([[menu itemAtIndex:0] isSeparatorItem], "leading separator preserved");
	it = mi(menu, @"SectionHdr");
	check_that(it != nil && it.indentationLevel == 1 && ([NSMenuItem respondsToSelector:@selector(sectionHeaderWithTitle:)] ? it.isSectionHeader : !it.enabled),
	    "CopyAppMenu header item formatted as section header");
	for (i = 0; i < 5; i++) { it = mi(menu, mks[i].t); check_that(it.state == mks[i].st && (!mks[i].mix || it.mixedStateImage), mks[i].m); }
	it = mi(menu, @"DisabledItem"); check_that(!it.enabled && it.indentationLevel == 2, "disabled and indent preserved");
	it = mi(menu, @"ParentNoClick"); sub = it.submenu;
	check_that(sub && it.action != @selector(appMenuAction:) && !it.representedObject && mi(sub, @"SubLeaf").action == @selector(appMenuAction:),
	    "non-parent-selectable submenu parent does not run appMenuAction");
	it = mi(menu, @"ParentClickable");
	check_that(it.submenu && it.action == @selector(appMenuAction:) && [it.representedObject[@"tag"] isEqual:@18], "parent-selectable submenu parent retains action and tag");
	for (i = 0; i < 4; i++) { it = mi(menu, dyns[i].t); check_that(it.isAlternate == dyns[i].alt && it.keyEquivalentModifierMask == dyns[i].mask, dyns[i].m); }
	check_that(!mi(menu, @"SuppressedIcon").image, "icon-enabled false suppresses icon");
	it = mi(menu, @"FlatIconItem"); check_that(it.image && NSEqualSizes(it.image.size, NSMakeSize(16, 16)), "flat-icon scaled to 16x16");
	it = mi(menu, @"SysIconItem"); check_that(it.image && NSEqualSizes(it.image.size, NSMakeSize(16, 16)), "system-icon scaled to 16x16");

	m.modFlags = NSEventModifierFlagOption | NSEventModifierFlagShift; invoke(mi(sub, @"SubLeaf"));
	check_that(m.lastAppMenuPID == 555 && m.lastAppMenuCommand == 2 && m.lastAppMenuTag == 17 &&
	    m.lastAppMenuModifiers == (0x800u | 0x200u) && m.lastAppMenuDisplay == 42 && [m.lastAppMenuTitle isEqual:@"SubLeaf"],
	    "CopyAppMenu dispatch forwards PID, command, tag, Carbon modifiers, displayID, title");
	m.modFlags = 0;

	it = mi(menu, d1.lastPathComponent); check_that(it && it.image && mi(menu, d2.lastPathComponent), "recent documents added with icons");
	opts = mi(menu, @"Options").submenu; check_that(opts != nil, "Options submenu exists");
	it = mi(opts, @"Keep in Panel"); check_that(it != nil, "non-persistent app has Keep in Panel");
	invoke(it); check_that(m.lastKeptFlag && [m.lastKeptURL isEqual:appURL], "Keep in Panel invokes setKept:YES");
	it = mi(opts, @"Open at Login"); check_that(it && it.state == NSControlStateValueOn, "Open at Login reflects current login state");
	invoke(it); check_that(!m.lastLoginFlag && [m.lastLoginURL isEqual:appURL], "Open at Login toggles off");
	it = mi(opts, @"Show in Finder"); check_that(it != nil, "Show in Finder present in Options");
	invoke(it); check_that([m.lastRevealedURL isEqual:appURL], "Show in Finder calls revealURL");
	it = mi(opts, @"Assign To"); check_that(it && !it.enabled, "Assign To disabled header present");
	it = mi(opts, @"All Desktops"); check_that(it && it.indentationLevel == 1 && it.state == NSControlStateValueOn, "All Desktops checked when bound to AllSpaces");
	it = mi(opts, @"This Desktop"); check_that(it && it.indentationLevel == 1, "This Desktop present");
	invoke(it); check_that([m.lastSpaceBindingUUID isEqual:@"SP-CUR"] && [m.lastSpaceBindingBundle isEqual:@"com.example.testapp"] && [m.lastSpaceBindingPIDs isEqual:@[@555]],
	    "Assign To space click forwards UUID, bundle, and pids");

	check_that(mi(menu, @"Show All Windows") != nil, "Show All Windows present");
	it = mi(menu, @"Hide"); check_that(it && !it.isAlternate && !it.keyEquivalentModifierMask, "Hide primary item present with 0 modifiers");
	it = mi(menu, @"Hide Others"); check_that(it && it.isAlternate && it.keyEquivalentModifierMask == NSEventModifierFlagOption && it.enabled,
	    "Hide Others Option alternate enabled when other apps visible");
	invoke(it); check_that([m.lastHideOthersKeep isEqual:@[@555]], "Hide Others forwards item pids to keep visible");
	it = mi(menu, @"Quit"); check_that(it && !it.isAlternate && !it.keyEquivalentModifierMask, "Quit primary item present with 0 modifiers");
	it = mi(menu, @"Force Quit"); check_that(it && it.isAlternate && it.keyEquivalentModifierMask == NSEventModifierFlagOption, "Force Quit Option alternate present");
	invoke(it); check_that(m.lastForceQuitPID == 555, "Force Quit dispatches forceQuitPID");
}

static void test_fallback_windows_and_hidden_and_unresponsive(void) {
	DockMenuTestModel *m = [DockMenuTestModel new];
	NSMenu *menu;
	NSMenuItem *it;

	check_section("Fallback windows, hidden app, unresponsive app, Hide Others disabled");
	m.apps = @[mkApp(getpid(), @"FallbackApp", @"com.example.fallback", nil, YES, NO)];
	m.windowsByPID = @{@(getpid()): @[@{@"wid": @71, @"title": @"Active Win", @"active": @YES, @"minimized": @NO},
	    @{@"wid": @72, @"title": @"Min Win", @"active": @NO, @"minimized": @YES}]};
	[m refresh]; menu = [m contextMenuForItem:@"bundle:com.example.fallback"];
	it = mi(menu, @"Active Win"); check_that(it && it.state == NSControlStateValueOn && it.image, "fallback active window has checkmark and window icon");
	invoke(it); check_that(m.lastFocusedPID == getpid() && m.lastFocusedWID == 71, "clicking fallback window dispatches focusWindowPID:wid:");
	it = mi(menu, @"Min Win"); check_that(it && it.state == NSControlStateValueMixed && it.mixedStateImage, "fallback minimized window has mixed diamond state");
	check_that(!mi(menu, @"Hide Others").enabled, "Hide Others disabled when no other visible apps");
	invoke(mi(menu, @"Show All Windows")); check_that(m.lastExposePID == getpid(), "Show All Windows invokes showAllWindowsForApp:");

	m.apps = @[mkApp(888, @"HiddenApp", @"com.example.hidden", @"file:///Applications/Hidden.app", NO, YES)];
	[m refresh]; menu = [m contextMenuForItem:@"file:///Applications/Hidden.app"];
	check_that(menu && mi(menu, @"Show") && !mi(menu, @"Hide") && !mi(menu, @"Hide Others"), "hidden app replaces Hide/Hide Others with Show");

	m.apps = @[mkApp(777, @"HungApp", @"com.example.hung", @"file:///Applications/Hung.app", NO, NO)];
	m.unresponsivePIDs = [NSSet setWithObject:@777]; m.appMenusByPID = @{@777: @[@{@"name": @"ShouldSkip", @"command": @2}]};
	m.windowsByPID = @{@777: @[@{@"wid": @77, @"title": @"SkipWin"}]};
	[m refresh]; menu = [m contextMenuForItem:@"file:///Applications/Hung.app"];
	it = mi(menu, @"Application Not Responding"); check_that(menu && it && !it.enabled, "unresponsive app shows disabled Application Not Responding");
	check_that(menu && !mi(menu, @"ShouldSkip") && !mi(menu, @"SkipWin"), "unresponsive app skips app menu and window fallback entries");
	it = mi(menu, @"Force Quit"); check_that(menu && !mi(menu, @"Quit") && it && !it.isAlternate, "unresponsive app replaces Quit with non-alternate Force Quit");
}

static void test_finder_options_and_relaunch(void) {
	DockMenuTestModel *m = [DockMenuTestModel new];
	NSString *fid = @"file:///System/Library/CoreServices/Finder.app";
	NSMenu *menu, *opts;
	NSMenuItem *it;

	check_section("Finder menu parity (Assign To only, no Quit, conditional Relaunch)");
	m.apps = @[mkApp(101, @"Finder", @"com.apple.finder", fid, NO, NO)];
	m.managedSpaces = @[mkDisp(mkSp(@"SP1", 0, 1), @[mkSp(@"SP1", 0, 1)])];
	[m refresh]; menu = [m contextMenuForItem:fid];
	check_that(menu && !mi(menu, @"Options") && !mi(menu, @"Quit") && !mi(menu, @"Relaunch"), "Finder hides Options on 1 space, omits Quit, hides Relaunch without Option");
	m.managedSpaces = @[mkDisp(mkSp(@"SP1", 0, 1), @[mkSp(@"SP1", 0, 1), mkSp(@"SP2", 0, 2)])]; m.modFlags = NSEventModifierFlagOption;
	menu = [m contextMenuForItem:fid]; opts = mi(menu, @"Options").submenu;
	check_that(opts && mi(opts, @"Assign To") && !mi(opts, @"Remove from Dock") && !mi(opts, @"Keep in Panel") && !mi(opts, @"Open at Login") && !mi(opts, @"Show in Finder"),
	    "Finder Options contains only Assign To across multiple spaces");
	it = mi(menu, @"Relaunch"); check_that(it && !mi(menu, @"Quit"), "Finder shows Relaunch (never Quit) when Option held");
	invoke(it); check_that(m.lastRelaunchPID == 101, "Finder Relaunch dispatches relaunchFinderPID");
}

static void test_non_running_and_other_items(void) {
	DockMenuTestModel *m = [DockMenuTestModel new];
	NSURL *pinnedURL = [NSURL fileURLWithPath:@"/Applications/Pinned.app"], *dirURL = [NSURL fileURLWithPath:@"/tmp/DocsFolder"];
	NSURL *fileURL = [NSURL fileURLWithPath:@"/tmp/ReadMe.txt"], *webURL = [NSURL URLWithString:@"https://example.org/"];
	NSMenu *menu, *opts;
	NSMenuItem *it;

	check_section("Non-running app & directory/file/url/spacer tiles");
	m.prefs = @{
		@"persistent-apps": @[
			@{@"tile-type": @"file-tile", @"tile-data": @{@"bundle-identifier": @"com.example.pinned", @"file-label": @"Pinned", @"file-data": @{@"_CFURLString": pinnedURL.absoluteString}}},
			@{@"tile-type": @"spacer-tile", @"GUID": @1234}
		],
		@"persistent-others": @[
			@{@"tile-type": @"directory-tile", @"tile-data": @{@"file-label": @"DocsFolder", @"file-data": @{@"_CFURLString": dirURL.absoluteString}, @"arrangement": @2, @"displayas": @1, @"showas": @3}},
			@{@"tile-type": @"file-tile", @"tile-data": @{@"file-label": @"ReadMe", @"file-data": @{@"_CFURLString": fileURL.absoluteString}}},
			@{@"tile-type": @"url-tile", @"tile-data": @{@"label": @"Example", @"url": @{@"_CFURLString": webURL.absoluteString}}}
		]
	};
	m.pluginsByPath = @{pinnedURL.path: @[[[NSMenuItem alloc] initWithTitle:@"PluginAction" action:nil keyEquivalent:@""]]};
	m.recentsByBundle = @{@"com.example.pinned": @[[NSURL fileURLWithPath:@"/tmp/RecentPinned.txt"]]};
	m.managedSpaces = @[mkDisp(mkSp(@"S1", 0, 1), @[mkSp(@"S1", 0, 1), mkSp(@"S2", 0, 2)])]; [m refresh];

	menu = [m contextMenuForItem:pinnedURL.absoluteString];
	check_that(mi(menu, @"PluginAction") && mi(menu, @"RecentPinned.txt") && mi(menu, @"Options") && mi(menu, @"Open") && !mi(menu, @"Show All Windows") && !mi(menu, @"Hide") && !mi(menu, @"Quit"),
	    "non-running app shows plugin items, recents, Options, Open only");
	opts = mi(menu, @"Options").submenu; it = mi(opts, @"Remove from Dock"); check_that(it != nil, "persistent app has Remove from Dock");
	invoke(it); check_that(!m.lastKeptFlag && [m.lastKeptURL isEqual:pinnedURL], "Remove from Dock calls setKept:NO");
	check_that([m contextMenuForItem:@"persistent-apps:spacer:1234"] == nil, "spacer returns nil menu");

	menu = [m contextMenuForItem:dirURL.absoluteString];
	check_that(mi(menu, @"Sort by") && mi(menu, @"Date Added").state == NSControlStateValueOn && mi(menu, @"Name").state == NSControlStateValueOff &&
	    mi(menu, @"Display as") && mi(menu, @"Folder").state == NSControlStateValueOn && mi(menu, @"View content as") && mi(menu, @"List").state == NSControlStateValueOn &&
	    mi(menu, @"Open \u201cDocsFolder\u201d"), "directory tile exposes Sort by / Display as / View content as / Open");
	invoke(mi(menu, @"Name"));
	check_that([m.lastOtherKey isEqual:@"arrangement"] && [m.lastOtherValue isEqual:@1] && [m.lastOtherURL isEqual:dirURL], "directory sort click calls setOtherOption:value:forURL:");
	opts = mi(menu, @"Options").submenu;
	check_that(opts && mi(opts, @"Show in Finder") && mi(opts, @"Remove from Dock"), "directory Options has Remove from Dock and Show in Finder");
	invoke(mi(opts, @"Remove from Dock")); check_that([m.lastRemovedOtherURL isEqual:dirURL], "directory Remove from Dock calls removeOtherURL:");

	menu = [m contextMenuForItem:fileURL.absoluteString]; opts = mi(menu, @"Options").submenu;
	check_that(opts && mi(opts, @"Remove from Dock") && mi(opts, @"Open at Login") && mi(opts, @"Show in Finder") && mi(menu, @"Open \u201cReadMe\u201d"),
	    "file tile has Options submenu and Open item");

	menu = [m contextMenuForItem:webURL.absoluteString]; it = mi(menu, @"Remove from Dock");
	check_that(it && !mi(menu, @"Options") && mi(menu, @"Open"), "url tile has top-level Remove from Dock and Open");
	invoke(it); check_that([m.lastRemovedOtherURL isEqual:webURL], "url Remove from Dock calls removeOtherURL:");
}

int main(void) {
	@autoreleasepool {
		[NSApplication sharedApplication].activationPolicy = NSApplicationActivationPolicyProhibited;
		test_app_menu_c_helpers(); test_window_and_space_c_helpers(); test_copy_app_menu_decoding_and_dispatch();
		test_fallback_windows_and_hidden_and_unresponsive(); test_finder_options_and_relaunch(); test_non_running_and_other_items();
	}
	return check_finish("dock-menu");
}
