/*
 * Comprehensive tests for native Dock right-click menu parity in panel-items.
 * Exercises C99 window/space/app-menu helpers and MAK4DockItems context menus
 * without touching live desktop windows, Dock preferences, or external apps.
 */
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

@interface MAK4DockItems (TestingSeams)
- (NSDictionary *)readPreferences;
- (NSArray *)runningApplications;
- (NSArray *)appMenuEntriesForPID:(pid_t)pid;
- (NSArray<NSDictionary *> *)fallbackWindowsForPID:(pid_t)pid
                                            active:(BOOL)active;
- (BOOL)isPIDUnresponsive:(pid_t)pid;
- (NSArray<NSURL *> *)recentDocumentsForBundle:(NSString *)bundle;
- (NSArray<NSMenuItem *> *)pluginItemsForURL:(NSURL *)app;
- (BOOL)opensAtLoginForURL:(NSURL *)app;
- (CFArrayRef)copyManagedDisplaySpaces;
- (NSString *)spaceBindingForBundle:(NSString *)bundle;
- (NSEventModifierFlags)currentModifierFlags;
- (NSUInteger)visibleOtherApplicationCountForItem:(NSDictionary *)item;
- (void)performAppMenuPID:(pid_t)pid
                  command:(uint32_t)cmd
                      tag:(uint64_t)tag
                modifiers:(uint32_t)mods
                  display:(int32_t)display
                    title:(NSString *)title;
- (void)focusWindowPID:(pid_t)pid wid:(uint32_t)wid;
- (void)setOtherOption:(NSString *)key
                 value:(NSNumber *)value
                forURL:(NSURL *)url;
- (void)removeOtherURL:(NSURL *)url;
- (void)setSpaceBinding:(NSString *)spaceUUID
              forBundle:(NSString *)bundle
                   pids:(NSArray<NSNumber *> *)pids;
- (void)setKept:(BOOL)keep
         forURL:(NSURL *)app
         bundle:(NSString *)bundle
          label:(NSString *)label;
- (void)setOpensAtLogin:(BOOL)on forURL:(NSURL *)app;
- (void)hideOthersKeepingPIDs:(NSArray<NSNumber *> *)pids;
- (void)relaunchFinderPID:(pid_t)pid;
- (void)forceQuitPID:(pid_t)pid;
- (void)showAllWindowsForApp:(NSRunningApplication *)app;
- (void)revealURL:(NSURL *)url;
@end

@interface DockMenuTestModel : MAK4DockItems
@property(nonatomic, copy) NSDictionary *prefs;
@property(nonatomic, copy) NSArray *apps;
@property(nonatomic, copy) NSDictionary<NSNumber *, NSArray *> *appMenusByPID;
@property(nonatomic, copy)
    NSDictionary<NSNumber *, NSArray<NSDictionary *> *> *windowsByPID;
@property(nonatomic, copy) NSSet<NSNumber *> *unresponsivePIDs;
@property(nonatomic, copy)
    NSDictionary<NSString *, NSArray<NSURL *> *> *recentsByBundle;
@property(nonatomic, copy)
    NSDictionary<NSString *, NSArray<NSMenuItem *> *> *pluginsByPath;
@property(nonatomic, copy) NSSet<NSString *> *loginPaths;
@property(nonatomic, strong) NSArray *managedSpaces;
@property(nonatomic, copy) NSDictionary<NSString *, NSString *> *spaceBindings;
@property(nonatomic, assign) NSEventModifierFlags modFlags;
@property(nonatomic, assign) NSUInteger visibleOtherApps;

@property(nonatomic, assign) pid_t lastAppMenuPID;
@property(nonatomic, assign) uint32_t lastAppMenuCommand;
@property(nonatomic, assign) uint64_t lastAppMenuTag;
@property(nonatomic, assign) uint32_t lastAppMenuModifiers;
@property(nonatomic, assign) int32_t lastAppMenuDisplay;
@property(nonatomic, copy) NSString *lastAppMenuTitle;

@property(nonatomic, assign) pid_t lastFocusedPID;
@property(nonatomic, assign) uint32_t lastFocusedWID;
@property(nonatomic, copy) NSString *lastOtherKey;
@property(nonatomic, strong) NSNumber *lastOtherValue;
@property(nonatomic, strong) NSURL *lastOtherURL;
@property(nonatomic, strong) NSURL *lastRemovedOtherURL;
@property(nonatomic, copy) NSString *lastSpaceBindingUUID;
@property(nonatomic, copy) NSString *lastSpaceBindingBundle;
@property(nonatomic, copy) NSArray<NSNumber *> *lastSpaceBindingPIDs;
@property(nonatomic, assign) BOOL lastKeptFlag;
@property(nonatomic, strong) NSURL *lastKeptURL;
@property(nonatomic, assign) BOOL lastLoginFlag;
@property(nonatomic, strong) NSURL *lastLoginURL;
@property(nonatomic, copy) NSArray<NSNumber *> *lastHideOthersKeep;
@property(nonatomic, assign) pid_t lastRelaunchPID;
@property(nonatomic, assign) pid_t lastForceQuitPID;
@property(nonatomic, assign) pid_t lastExposePID;
@property(nonatomic, strong) NSURL *lastRevealedURL;
@end

@implementation DockMenuTestModel
- (NSDictionary *)readPreferences { return self.prefs ?: @{}; }
- (NSArray *)runningApplications { return self.apps ?: @[]; }
- (NSArray *)appMenuEntriesForPID:(pid_t)pid {
	return self.appMenusByPID[@(pid)];
}
- (NSArray<NSDictionary *> *)fallbackWindowsForPID:(pid_t)pid
                                            active:(BOOL)active {
	(void)active;
	return self.windowsByPID[@(pid)] ?: @[];
}
- (BOOL)isPIDUnresponsive:(pid_t)pid {
	return [self.unresponsivePIDs containsObject:@(pid)];
}
- (NSArray<NSURL *> *)recentDocumentsForBundle:(NSString *)bundle {
	return self.recentsByBundle[bundle] ?: @[];
}
- (NSArray<NSMenuItem *> *)pluginItemsForURL:(NSURL *)app {
	return app.path ? (self.pluginsByPath[app.path] ?: @[]) : @[];
}
- (BOOL)opensAtLoginForURL:(NSURL *)app {
	return app.path && [self.loginPaths containsObject:app.path];
}
- (CFArrayRef)copyManagedDisplaySpaces {
	return self.managedSpaces ? CFBridgingRetain(self.managedSpaces) : NULL;
}
- (NSString *)spaceBindingForBundle:(NSString *)bundle {
	return self.spaceBindings[bundle];
}
- (NSEventModifierFlags)currentModifierFlags { return self.modFlags; }
- (NSUInteger)visibleOtherApplicationCountForItem:(NSDictionary *)item {
	(void)item;
	return self.visibleOtherApps;
}
- (void)performAppMenuPID:(pid_t)pid
                  command:(uint32_t)cmd
                      tag:(uint64_t)tag
                modifiers:(uint32_t)mods
                  display:(int32_t)display
                    title:(NSString *)title {
	self.lastAppMenuPID = pid;
	self.lastAppMenuCommand = cmd;
	self.lastAppMenuTag = tag;
	self.lastAppMenuModifiers = mods;
	self.lastAppMenuDisplay = display;
	self.lastAppMenuTitle = title;
}
- (void)focusWindowPID:(pid_t)pid wid:(uint32_t)wid {
	self.lastFocusedPID = pid;
	self.lastFocusedWID = wid;
}
- (void)setOtherOption:(NSString *)key
                 value:(NSNumber *)value
                forURL:(NSURL *)url {
	self.lastOtherKey = key;
	self.lastOtherValue = value;
	self.lastOtherURL = url;
}
- (void)removeOtherURL:(NSURL *)url { self.lastRemovedOtherURL = url; }
- (void)setSpaceBinding:(NSString *)spaceUUID
              forBundle:(NSString *)bundle
                   pids:(NSArray<NSNumber *> *)pids {
	self.lastSpaceBindingUUID = spaceUUID;
	self.lastSpaceBindingBundle = bundle;
	self.lastSpaceBindingPIDs = pids;
}
- (void)setKept:(BOOL)keep
         forURL:(NSURL *)app
         bundle:(NSString *)bundle
          label:(NSString *)label {
	(void)bundle;
	(void)label;
	self.lastKeptFlag = keep;
	self.lastKeptURL = app;
}
- (void)setOpensAtLogin:(BOOL)on forURL:(NSURL *)app {
	self.lastLoginFlag = on;
	self.lastLoginURL = app;
}
- (void)hideOthersKeepingPIDs:(NSArray<NSNumber *> *)pids {
	self.lastHideOthersKeep = pids;
}
- (void)relaunchFinderPID:(pid_t)pid { self.lastRelaunchPID = pid; }
- (void)forceQuitPID:(pid_t)pid { self.lastForceQuitPID = pid; }
- (void)showAllWindowsForApp:(NSRunningApplication *)app {
	self.lastExposePID = app.processIdentifier;
}
- (void)revealURL:(NSURL *)url { self.lastRevealedURL = url; }
@end

static void invokeMenuItem(NSMenuItem *item) {
	void (*fn)(id, SEL, id);

	if (!item || !item.target || !item.action) return;
	fn = (void (*)(id, SEL, id))[item.target methodForSelector:item.action];
	fn(item.target, item.action, item);
}

static NSMenuItem *menuItemAt(NSMenu *menu, NSString *title) {
	return [menu itemWithTitle:title];
}

static NSData *sampleIconTIFFData(void) {
	NSImage *img = [[NSImage alloc] initWithSize:NSMakeSize(8, 8)];
	[img lockFocus];
	[NSColor.whiteColor setFill];
	NSRectFill(NSMakeRect(0, 0, 8, 8));
	[img unlockFocus];
	return img.TIFFRepresentation;
}

static CFStringRef test_copy_title(uint32_t wid, void *ctx) {
	NSDictionary *map = (__bridge NSDictionary *)ctx;
	NSString *s = map[@(wid)];
	return s ? (CFStringRef)CFBridgingRetain(s) : NULL;
}

static uint64_t test_window_space(uint32_t wid, void *ctx) {
	NSDictionary *map = (__bridge NSDictionary *)ctx;
	NSNumber *n = map[@(wid)];
	return n ? n.unsignedLongLongValue : 0;
}

static NSDictionary *cgWindowDict(pid_t pid, int layer, int wid,
    NSString *name, BOOL onscreen, double width, double height) {
	NSMutableDictionary *d = [@{
		(__bridge NSString *)kCGWindowOwnerPID: @(pid),
		(__bridge NSString *)kCGWindowLayer: @(layer),
		(__bridge NSString *)kCGWindowNumber: @(wid),
		(__bridge NSString *)kCGWindowIsOnscreen: @(onscreen),
		(__bridge NSString *)kCGWindowBounds: @{
			@"X": @10, @"Y": @20,
			@"Width": @(width), @"Height": @(height)
		}
	} mutableCopy];
	if (name) d[(__bridge NSString *)kCGWindowName] = name;
	return d;
}

static void test_app_menu_c_helpers(void) {
	check_section("app-menu C99 helpers");
	check_equal_ull(mak4_app_menu_adjust_slot(0x110000000ULL, 0x10000000ULL,
	    0x20000000ULL), 0x120000000ULL, "positive ASLR slide delta");
	check_equal_ull(mak4_app_menu_adjust_slot(0x120000000ULL, 0x20000000ULL,
	    0x10000000ULL), 0x110000000ULL, "negative ASLR slide delta");
	check_equal_ull(mak4_app_menu_adjust_slot(0x123450000ULL, 0x4000ULL,
	    0x4000ULL), 0x123450000ULL, "equal ASLR slide keeps address");
	check_equal_ull(mak4_app_menu_adjust_slot(0, 0x1000ULL, 0x2000ULL),
	    0, "zero slot stays zero");

	check_equal_ull(mak4_app_menu_decode_dynamic_modifiers(0), 0,
	    "dynamic 0 decodes to 0");
	check_equal_ull(mak4_app_menu_decode_dynamic_modifiers(0x1u),
	    NSEventModifierFlagOption, "dynamic 0x1 decodes Option");
	check_equal_ull(mak4_app_menu_decode_dynamic_modifiers(0x2u),
	    NSEventModifierFlagCommand, "dynamic 0x2 decodes Command");
	check_equal_ull(mak4_app_menu_decode_dynamic_modifiers(0x4u),
	    NSEventModifierFlagControl, "dynamic 0x4 decodes Control");
	check_equal_ull(mak4_app_menu_decode_dynamic_modifiers(0x8u),
	    NSEventModifierFlagShift, "dynamic 0x8 decodes Shift");
	check_equal_ull(mak4_app_menu_decode_dynamic_modifiers(0x9u),
	    NSEventModifierFlagOption | NSEventModifierFlagShift,
	    "dynamic 0x9 decodes Option|Shift");
	check_equal_ull(mak4_app_menu_decode_dynamic_modifiers(0x3u),
	    NSEventModifierFlagOption | NSEventModifierFlagCommand,
	    "dynamic 0x3 decodes Option|Command");
}

static void test_window_and_space_c_helpers(void) {
	NSArray *cg = @[
		cgWindowDict(200, 0, 10, @"Other App", YES, 400, 300),
		cgWindowDict(100, 3, 11, @"Floating", YES, 400, 300),
		cgWindowDict(100, 0, 12, @"ZeroSized", YES, 0, 300),
		cgWindowDict(100, 0, 13, @"ActiveDoc", YES, 800, 600),
		cgWindowDict(100, 0, 14, @"OtherSpaceDoc", NO, 800, 600),
		cgWindowDict(100, 0, 15, nil, NO, 800, 600),
		cgWindowDict(100, 0, 16, nil, NO, 800, 600)
	];
	NSDictionary *titles = @{@15: @"MinimizedDoc"};
	NSDictionary *spaces = @{@13: @101, @14: @102};
	struct mak4_app_window out[8];
	size_t n;

	check_section("app-windows & dock-spaces C99 helpers");
	n = mak4_app_windows_from_cg(100, (__bridge CFArrayRef)cg,
	    test_copy_title, NULL, (__bridge void *)titles, out, 8);
	check_equal_ull(n, 3, "only PID 100, layer 0, sized, titled windows kept");
	n = mak4_app_windows_from_cg(100,
	    (__bridge CFArrayRef)@[
		    cgWindowDict(100, 0, 13, @"ActiveDoc", YES, 800, 600),
		    cgWindowDict(100, 0, 14, @"OtherSpaceDoc", NO, 800, 600),
		    cgWindowDict(100, 0, 15, @"MinimizedDoc", NO, 800, 600)
	    ],
	    NULL, test_window_space, (__bridge void *)spaces, out, 2);
	check_equal_ull(n, 3, "reports total matched windows beyond cap");
	check_that(out[0].wid == 13 && out[0].active == 1 &&
	    out[0].minimized == 0 && out[0].space_id == 101 &&
	    strcmp(out[0].title, "ActiveDoc") == 0,
	    "onscreen window marked active with space ID");
	check_that(out[1].wid == 14 && out[1].active == 0 &&
	    out[1].minimized == 0 && out[1].space_id == 102,
	    "offscreen window with space ID is not marked minimized");
	n = mak4_app_windows_from_cg(100,
	    (__bridge CFArrayRef)@[
		    cgWindowDict(100, 0, 15, @"MinimizedDoc", NO, 800, 600)
	    ],
	    NULL, test_window_space, (__bridge void *)spaces, out, 4);
	check_that(n == 1 && out[0].minimized == 1 && out[0].active == 0,
	    "offscreen window with space 0 is marked minimized");

	{
		NSArray *oneSpace = @[
			@{
				@"Current Space": @{@"uuid": @"S1", @"type": @0, @"id64": @1},
				@"Spaces": @[
					@{@"uuid": @"S1", @"type": @0, @"id64": @1},
					@{@"uuid": @"FS1", @"type": @4, @"id64": @2}
				]
			}
		];
		NSArray *twoSpaces = @[
			@{
				@"Current Space": @{@"uuid": @"S1", @"type": @0, @"id64": @11},
				@"Spaces": @[
					@{@"uuid": @"S1", @"type": @0, @"id64": @11},
					@{@"uuid": @"S2", @"type": @0, @"id64": @12}
				]
			}
		];
		NSArray *twoDisplays = @[
			@{
				@"Current Space": @{@"uuid": @"D1S1", @"type": @0, @"id64": @21},
				@"Spaces": @[
					@{@"uuid": @"D1S1", @"type": @0, @"id64": @21}
				]
			},
			@{
				@"Current Space": @{@"uuid": @"D2S1", @"type": @0, @"id64": @31},
				@"Spaces": @[
					@{@"uuid": @"D2S1", @"type": @0, @"id64": @31}
				]
			}
		];
		struct mak4_space_choice choices[16];
		int visible = 1;
		size_t m;
		NSDictionary *ws;

		m = mak4_dock_space_menu_build((__bridge CFArrayRef)oneSpace,
		    NULL, choices, 16, &visible);
		check_that(visible == 0 && m == 0,
		    "single display with 1 user space (+ fullscreen tile) hides Assign To");

		m = mak4_dock_space_menu_build((__bridge CFArrayRef)twoSpaces,
		    CFSTR("S1"), choices, 16, &visible);
		check_that(visible == 1 && m == 3,
		    "1 display with 2 user spaces builds All/This/None");
		check_that(choices[0].kind == MAK4_SPACE_CHOICE_ALL &&
		    strcmp(choices[0].title, "All Desktops") == 0 && !choices[0].checked,
		    "All Desktops unchecked when S1 bound");
		check_that(choices[1].kind == MAK4_SPACE_CHOICE_THIS_DESKTOP &&
		    strcmp(choices[1].title, "This Desktop") == 0 && choices[1].checked,
		    "This Desktop checked for S1");
		check_that(choices[2].kind == MAK4_SPACE_CHOICE_NONE &&
		    strcmp(choices[2].title, "None") == 0 && !choices[2].checked,
		    "None unchecked when S1 bound");

		m = mak4_dock_space_menu_build((__bridge CFArrayRef)twoSpaces,
		    CFSTR("S2"), choices, 16, &visible);
		check_that(m == 4 && choices[2].kind == MAK4_SPACE_CHOICE_OTHER_DESKTOP &&
		    strcmp(choices[2].title, "Desktop 2") == 0 && choices[2].checked,
		    "non-current bound user space adds checked Desktop 2");

		m = mak4_dock_space_menu_build((__bridge CFArrayRef)twoSpaces,
		    NULL, choices, 16, &visible);
		check_that(m == 3 && choices[2].checked == 1,
		    "NULL binding checks None");

		m = mak4_dock_space_menu_build((__bridge CFArrayRef)twoDisplays,
		    CFSTR("D2S1"), choices, 16, &visible);
		check_that(visible == 1 && m == 4 &&
		    strcmp(choices[1].title, "Desktop on Display 1") == 0 &&
		    strcmp(choices[2].title, "Desktop on Display 2") == 0 &&
		    choices[2].checked == 1,
		    "multi-display uses Desktop on Display N labels");

		ws = CFBridgingRelease(mak4_dock_ws_bindings_build(
		    (__bridge CFDictionaryRef)@{
			    @"com.a": @"AllSpaces",
			    @"com.b": @"S2",
			    @"com.c": @"MISSING"
		    },
		    (__bridge CFArrayRef)twoSpaces));
		check_that([ws[@"com.a"] isEqual:@"Sticky"] &&
		    [ws[@"com.b"] isEqual:@12] && ws[@"com.c"] == nil,
		    "WS bindings map AllSpaces->Sticky, UUID->id64, skip unknown");
	}

	{
		NSURL *dirA = [NSURL fileURLWithPath:@"/tmp/dirA"];
		NSURL *dirB = [NSURL fileURLWithPath:@"/tmp/dirB"];
		NSArray *rows = @[
			@{
				@"tile-type": @"directory-tile",
				@"tile-data": @{
					@"file-data": @{@"_CFURLString": dirA.absoluteString},
					@"arrangement": @1
				}
			},
			@{
				@"tile-type": @"directory-tile",
				@"tile-data": @{
					@"file-data": @{@"_CFURLString": dirB.absoluteString},
					@"displayas": @0
				}
			}
		];
		NSArray *updated = mak4_dock_update_other_rows(rows, dirA,
		    @"showas", @3, 0);
		NSArray *removed = mak4_dock_update_other_rows(rows, dirA,
		    nil, nil, 1);
		check_that(updated.count == 2 &&
		    [updated[0][@"tile-data"][@"showas"] isEqual:@3] &&
		    [updated[0][@"tile-data"][@"arrangement"] isEqual:@1] &&
		    [updated[1][@"tile-data"][@"displayas"] isEqual:@0],
		    "mak4_dock_update_other_rows updates matching row only");
		check_that(removed.count == 1 &&
		    [removed[0][@"tile-data"][@"file-data"][@"_CFURLString"]
		        isEqual:dirB.absoluteString],
		    "mak4_dock_update_other_rows removes matching row");
	}
}

static void test_copy_app_menu_decoding_and_dispatch(void) {
	DockMenuTestModel *model = [DockMenuTestModel new];
	NSData *tiff = sampleIconTIFFData();
	NSArray *ownEntries = @[
		@{@"separator": @YES},
		@{@"header": @YES, @"name": @"SectionHdr", @"indent": @1},
		@{@"name": @"DashItem", @"command": @2, @"tag": @10, @"mark": @1},
		@{@"name": @"CheckedItem", @"command": @2, @"tag": @11, @"mark": @2},
		@{@"name": @"MinimizedItem", @"command": @1, @"tag": @12, @"mark": @3},
		@{@"name": @"EditedItem", @"command": @2, @"tag": @13, @"mark": @4},
		@{@"name": @"UnicodeCheck", @"command": @2, @"tag": @14, @"mark": @"\u2713"},
		@{@"name": @"DisabledItem", @"command": @2, @"tag": @15, @"enabled": @NO, @"indent": @2},
		@{@"name": @"ParentNoClick", @"command": @2, @"tag": @16, @"sub": @[
			@{@"name": @"SubLeaf", @"command": @2, @"tag": @17}
		]},
		@{@"name": @"ParentClickable", @"command": @2, @"tag": @18,
		  @"parent-selectable": @YES, @"sub": @[
			@{@"name": @"SubLeaf2", @"command": @2, @"tag": @19}
		]},
		@{@"name": @"DynBase", @"command": @2, @"tag": @20, @"dynamic": @0, @"dynamic-break": @YES},
		@{@"name": @"DynOpt", @"command": @2, @"tag": @21, @"dynamic": @1},
		@{@"name": @"DynCmd", @"command": @2, @"tag": @22, @"dynamic": @2},
		@{@"name": @"AfterBreak", @"command": @2, @"tag": @23, @"dynamic": @1, @"dynamic-break": @YES},
		@{@"name": @"SuppressedIcon", @"command": @2, @"tag": @24, @"system-icon": @0x6777696e, @"icon-enabled": @NO},
		@{@"name": @"FlatIconItem", @"command": @2, @"tag": @25, @"flat-icon": tiff},
		@{@"name": @"SysIconItem", @"command": @2, @"tag": @26, @"system-icon": @0x6777696e}
	];
	NSMenu *menu, *options, *sub;
	NSMenuItem *item;
	NSURL *doc1 = [NSURL fileURLWithPath:@"/tmp/DocOne.txt"];
	NSURL *doc2 = [NSURL fileURLWithPath:@"/tmp/DocTwo.txt"];
	NSString *appPath = @"/Applications/TestApp.app";
	NSURL *appURL = [NSURL fileURLWithPath:appPath];
	NSString *itemID = appURL.absoluteString;

	check_section("Running app full CopyAppMenu decoding & standard menu");
	model.apps = @[@{
		@"pid": @555,
		@"label": @"TestApp",
		@"bundleIdentifier": @"com.example.testapp",
		@"url": itemID,
		@"active": @YES,
		@"hidden": @NO
	}];
	model.appMenusByPID = @{@555: ownEntries};
	model.windowsByPID = @{@555: @[@{@"wid": @999, @"title": @"ShouldNotAppear"}]};
	model.recentsByBundle = @{@"com.example.testapp": @[doc1, doc2]};
	model.loginPaths = [NSSet setWithObject:appPath];
	model.managedSpaces = @[@{
		@"Current Space": @{@"uuid": @"SP-CUR", @"type": @0, @"id64": @10},
		@"Spaces": @[
			@{@"uuid": @"SP-CUR", @"type": @0, @"id64": @10},
			@{@"uuid": @"SP-2", @"type": @0, @"id64": @11}
		]
	}];
	model.spaceBindings = @{@"com.example.testapp": @"AllSpaces"};
	model.visibleOtherApps = 2;
	[model refresh];

	menu = [model contextMenuForItem:itemID displayID:42];
	check_that(menu != nil, "context menu created");
	check_that(menuItemAt(menu, @"ShouldNotAppear") == nil,
	    "fallback windows suppressed when CopyAppMenu has command == 1");
	check_that([[menu itemAtIndex:0] isSeparatorItem], "leading separator preserved");

	item = menuItemAt(menu, @"SectionHdr");
	check_that(item != nil && item.indentationLevel == 1 &&
	    ([NSMenuItem respondsToSelector:@selector(sectionHeaderWithTitle:)] ?
	        item.isSectionHeader : !item.enabled),
	    "CopyAppMenu header item formatted as section header");

	check_that(menuItemAt(menu, @"DashItem").state == NSControlStateValueMixed,
	    "mark 1 sets mixed dash");
	check_that(menuItemAt(menu, @"CheckedItem").state == NSControlStateValueOn,
	    "mark 2 sets checkmark");
	item = menuItemAt(menu, @"MinimizedItem");
	check_that(item.state == NSControlStateValueMixed && item.mixedStateImage != nil,
	    "mark 3 sets minimized diamond");
	item = menuItemAt(menu, @"EditedItem");
	check_that(item.state == NSControlStateValueMixed && item.mixedStateImage != nil,
	    "mark 4 sets edited bullet");
	check_that(menuItemAt(menu, @"UnicodeCheck").state == NSControlStateValueOn,
	    "unicode checkmark string sets On");

	item = menuItemAt(menu, @"DisabledItem");
	check_that(!item.enabled && item.indentationLevel == 2,
	    "disabled and indent preserved");

	item = menuItemAt(menu, @"ParentNoClick");
	sub = item.submenu;
	check_that(sub != nil && item.action != @selector(appMenuAction:) &&
	    item.representedObject == nil &&
	    menuItemAt(sub, @"SubLeaf").action == @selector(appMenuAction:),
	    "non-parent-selectable submenu parent does not run appMenuAction");
	item = menuItemAt(menu, @"ParentClickable");
	check_that(item.submenu != nil && item.action == @selector(appMenuAction:) &&
	    [item.representedObject[@"tag"] isEqual:@18],
	    "parent-selectable submenu parent retains action and tag");

	item = menuItemAt(menu, @"DynBase");
	check_that(!item.isAlternate && item.keyEquivalentModifierMask == 0,
	    "dynamic base not alternate with 0 modifiers");
	item = menuItemAt(menu, @"DynOpt");
	check_that(item.isAlternate &&
	    item.keyEquivalentModifierMask == NSEventModifierFlagOption,
	    "dynamic 1 inside group becomes Option alternate");
	item = menuItemAt(menu, @"DynCmd");
	check_that(item.isAlternate &&
	    item.keyEquivalentModifierMask == NSEventModifierFlagCommand,
	    "dynamic 2 inside group becomes Command alternate");
	item = menuItemAt(menu, @"AfterBreak");
	check_that(!item.isAlternate && item.keyEquivalentModifierMask == 0,
	    "dynamic-break starts a new primary item even when dynamic != 0");

	check_that(menuItemAt(menu, @"SuppressedIcon").image == nil,
	    "icon-enabled false suppresses icon");
	item = menuItemAt(menu, @"FlatIconItem");
	check_that(item.image != nil && NSEqualSizes(item.image.size, NSMakeSize(16, 16)),
	    "flat-icon scaled to 16x16");
	item = menuItemAt(menu, @"SysIconItem");
	check_that(item.image != nil && NSEqualSizes(item.image.size, NSMakeSize(16, 16)),
	    "system-icon scaled to 16x16");

	/* Dispatch with Option+Shift held during action */
	model.modFlags = NSEventModifierFlagOption | NSEventModifierFlagShift;
	invokeMenuItem(menuItemAt(sub, @"SubLeaf"));
	check_that(model.lastAppMenuPID == 555 && model.lastAppMenuCommand == 2 &&
	    model.lastAppMenuTag == 17 && model.lastAppMenuModifiers == (0x800u | 0x200u) &&
	    model.lastAppMenuDisplay == 42 && [model.lastAppMenuTitle isEqual:@"SubLeaf"],
	    "CopyAppMenu dispatch forwards PID, command, tag, Carbon modifiers, displayID, title");
	model.modFlags = 0;

	/* Recents */
	item = menuItemAt(menu, doc1.lastPathComponent);
	check_that(item != nil && item.image != nil && menuItemAt(menu, doc2.lastPathComponent) != nil,
	    "recent documents added with icons");

	/* Options submenu */
	options = menuItemAt(menu, @"Options").submenu;
	check_that(options != nil, "Options submenu exists");
	item = menuItemAt(options, @"Keep in Panel");
	check_that(item != nil, "non-persistent app has Keep in Panel");
	invokeMenuItem(item);
	check_that(model.lastKeptFlag && [model.lastKeptURL isEqual:appURL],
	    "Keep in Panel invokes setKept:YES");

	item = menuItemAt(options, @"Open at Login");
	check_that(item != nil && item.state == NSControlStateValueOn,
	    "Open at Login reflects current login state");
	invokeMenuItem(item);
	check_that(!model.lastLoginFlag && [model.lastLoginURL isEqual:appURL],
	    "Open at Login toggles off");

	item = menuItemAt(options, @"Show in Finder");
	check_that(item != nil, "Show in Finder present in Options");
	invokeMenuItem(item);
	check_that([model.lastRevealedURL isEqual:appURL],
	    "Show in Finder calls revealURL");

	item = menuItemAt(options, @"Assign To");
	check_that(item != nil && !item.enabled, "Assign To disabled header present");
	item = menuItemAt(options, @"All Desktops");
	check_that(item != nil && item.indentationLevel == 1 &&
	    item.state == NSControlStateValueOn,
	    "All Desktops checked when bound to AllSpaces");
	item = menuItemAt(options, @"This Desktop");
	check_that(item != nil && item.indentationLevel == 1, "This Desktop present");
	invokeMenuItem(item);
	check_that([model.lastSpaceBindingUUID isEqual:@"SP-CUR"] &&
	    [model.lastSpaceBindingBundle isEqual:@"com.example.testapp"] &&
	    [model.lastSpaceBindingPIDs isEqual:@[@555]],
	    "Assign To space click forwards UUID, bundle, and pids");

	/* Standard bottom items + Option alternates */
	check_that(menuItemAt(menu, @"Show All Windows") != nil, "Show All Windows present");
	item = menuItemAt(menu, @"Hide");
	check_that(item != nil && !item.isAlternate && item.keyEquivalentModifierMask == 0,
	    "Hide primary item present with 0 modifiers");
	item = menuItemAt(menu, @"Hide Others");
	check_that(item != nil && item.isAlternate &&
	    item.keyEquivalentModifierMask == NSEventModifierFlagOption && item.enabled,
	    "Hide Others Option alternate enabled when other apps visible");
	invokeMenuItem(item);
	check_that([model.lastHideOthersKeep isEqual:@[@555]],
	    "Hide Others forwards item pids to keep visible");

	item = menuItemAt(menu, @"Quit");
	check_that(item != nil && !item.isAlternate && item.keyEquivalentModifierMask == 0,
	    "Quit primary item present with 0 modifiers");
	item = menuItemAt(menu, @"Force Quit");
	check_that(item != nil && item.isAlternate &&
	    item.keyEquivalentModifierMask == NSEventModifierFlagOption,
	    "Force Quit Option alternate present");
	invokeMenuItem(item);
	check_that(model.lastForceQuitPID == 555, "Force Quit dispatches forceQuitPID");
}

static void test_fallback_windows_and_hidden_and_unresponsive(void) {
	DockMenuTestModel *model = [DockMenuTestModel new];
	NSString *selfID = @"bundle:com.example.fallback";
	NSMenu *menu;
	NSMenuItem *item;

	check_section("Fallback windows, hidden app, unresponsive app, Hide Others disabled");
	model.apps = @[@{
		@"pid": @(getpid()),
		@"label": @"FallbackApp",
		@"bundleIdentifier": @"com.example.fallback",
		@"active": @YES,
		@"hidden": @NO
	}];
	model.windowsByPID = @{@(getpid()): @[
		@{@"wid": @71, @"title": @"Active Win", @"active": @YES, @"minimized": @NO},
		@{@"wid": @72, @"title": @"Min Win", @"active": @NO, @"minimized": @YES}
	]};
	model.visibleOtherApps = 0;
	[model refresh];

	menu = [model contextMenuForItem:selfID];
	item = menuItemAt(menu, @"Active Win");
	check_that(item != nil && item.state == NSControlStateValueOn && item.image != nil,
	    "fallback active window has checkmark and window icon");
	invokeMenuItem(item);
	check_that(model.lastFocusedPID == getpid() && model.lastFocusedWID == 71,
	    "clicking fallback window dispatches focusWindowPID:wid:");

	item = menuItemAt(menu, @"Min Win");
	check_that(item != nil && item.state == NSControlStateValueMixed &&
	    item.mixedStateImage != nil,
	    "fallback minimized window has mixed diamond state");

	check_that(!menuItemAt(menu, @"Hide Others").enabled,
	    "Hide Others disabled when no other visible apps");

	/* Show All Windows calls showAllWindowsForApp on running app matching pid */
	invokeMenuItem(menuItemAt(menu, @"Show All Windows"));
	check_that(model.lastExposePID == getpid(),
	    "Show All Windows invokes showAllWindowsForApp:");

	/* Hidden app shows Show instead of Hide */
	model.apps = @[@{
		@"pid": @888,
		@"label": @"HiddenApp",
		@"bundleIdentifier": @"com.example.hidden",
		@"url": @"file:///Applications/Hidden.app",
		@"active": @NO,
		@"hidden": @YES
	}];
	[model refresh];
	menu = [model contextMenuForItem:@"file:///Applications/Hidden.app"];
	check_that(menu != nil && menuItemAt(menu, @"Show") != nil &&
	    menuItemAt(menu, @"Hide") == nil &&
	    menuItemAt(menu, @"Hide Others") == nil,
	    "hidden app replaces Hide/Hide Others with Show");

	/* Unresponsive app skips windows/app menus and exposes non-alternate Force Quit */
	model.apps = @[@{
		@"pid": @777,
		@"label": @"HungApp",
		@"bundleIdentifier": @"com.example.hung",
		@"url": @"file:///Applications/Hung.app",
		@"active": @NO,
		@"hidden": @NO
	}];
	model.unresponsivePIDs = [NSSet setWithObject:@777];
	model.appMenusByPID = @{@777: @[@{@"name": @"ShouldSkip", @"command": @2}]};
	model.windowsByPID = @{@777: @[@{@"wid": @77, @"title": @"SkipWin"}]};
	[model refresh];
	menu = [model contextMenuForItem:@"file:///Applications/Hung.app"];
	item = menuItemAt(menu, @"Application Not Responding");
	check_that(menu != nil && item != nil && !item.enabled,
	    "unresponsive app shows disabled Application Not Responding");
	check_that(menu != nil && menuItemAt(menu, @"ShouldSkip") == nil &&
	    menuItemAt(menu, @"SkipWin") == nil,
	    "unresponsive app skips app menu and window fallback entries");
	item = menuItemAt(menu, @"Force Quit");
	check_that(menu != nil && menuItemAt(menu, @"Quit") == nil &&
	    item != nil && !item.isAlternate,
	    "unresponsive app replaces Quit with non-alternate Force Quit");
}

static void test_finder_options_and_relaunch(void) {
	DockMenuTestModel *model = [DockMenuTestModel new];
	NSString *finderID = @"file:///System/Library/CoreServices/Finder.app";
	NSMenu *menu, *options;
	NSMenuItem *item;

	check_section("Finder menu parity (Assign To only, no Quit, conditional Relaunch)");
	model.apps = @[@{
		@"pid": @101,
		@"label": @"Finder",
		@"bundleIdentifier": @"com.apple.finder",
		@"url": finderID,
		@"active": @NO,
		@"hidden": @NO
	}];
	model.managedSpaces = @[@{
		@"Current Space": @{@"uuid": @"SP1", @"type": @0, @"id64": @1},
		@"Spaces": @[@{@"uuid": @"SP1", @"type": @0, @"id64": @1}]
	}];
	[model refresh];

	menu = [model contextMenuForItem:finderID];
	check_that(menu != nil && menuItemAt(menu, @"Options") == nil &&
	    menuItemAt(menu, @"Quit") == nil &&
	    menuItemAt(menu, @"Relaunch") == nil,
	    "Finder hides Options on 1 space, omits Quit, hides Relaunch without Option");

	model.managedSpaces = @[@{
		@"Current Space": @{@"uuid": @"SP1", @"type": @0, @"id64": @1},
		@"Spaces": @[
			@{@"uuid": @"SP1", @"type": @0, @"id64": @1},
			@{@"uuid": @"SP2", @"type": @0, @"id64": @2}
		]
	}];
	model.modFlags = NSEventModifierFlagOption;
	menu = [model contextMenuForItem:finderID];
	options = menuItemAt(menu, @"Options").submenu;
	check_that(options != nil && menuItemAt(options, @"Assign To") != nil &&
	    menuItemAt(options, @"Remove from Dock") == nil &&
	    menuItemAt(options, @"Keep in Panel") == nil &&
	    menuItemAt(options, @"Open at Login") == nil &&
	    menuItemAt(options, @"Show in Finder") == nil,
	    "Finder Options contains only Assign To across multiple spaces");
	item = menuItemAt(menu, @"Relaunch");
	check_that(item != nil && menuItemAt(menu, @"Quit") == nil,
	    "Finder shows Relaunch (never Quit) when Option held");
	invokeMenuItem(item);
	check_that(model.lastRelaunchPID == 101, "Finder Relaunch dispatches relaunchFinderPID");
}

static void test_non_running_and_other_items(void) {
	DockMenuTestModel *model = [DockMenuTestModel new];
	NSString *pinnedAppPath = @"/Applications/Pinned.app";
	NSURL *pinnedURL = [NSURL fileURLWithPath:pinnedAppPath];
	NSURL *dirURL = [NSURL fileURLWithPath:@"/tmp/DocsFolder"];
	NSURL *fileURL = [NSURL fileURLWithPath:@"/tmp/ReadMe.txt"];
	NSURL *webURL = [NSURL URLWithString:@"https://example.org/"];
	NSURL *docURL = [NSURL fileURLWithPath:@"/tmp/RecentPinned.txt"];
	NSMenuItem *pluginItem = [[NSMenuItem alloc] initWithTitle:@"PluginAction"
	                                                    action:nil
	                                             keyEquivalent:@""];
	NSMenu *menu, *options;
	NSMenuItem *item;

	check_section("Non-running app & directory/file/url/spacer tiles");
	model.prefs = @{
		@"persistent-apps": @[
			@{
				@"tile-type": @"file-tile",
				@"tile-data": @{
					@"bundle-identifier": @"com.example.pinned",
					@"file-label": @"Pinned",
					@"file-data": @{@"_CFURLString": pinnedURL.absoluteString}
				}
			},
			@{
				@"tile-type": @"spacer-tile",
				@"GUID": @1234
			}
		],
		@"persistent-others": @[
			@{
				@"tile-type": @"directory-tile",
				@"tile-data": @{
					@"file-label": @"DocsFolder",
					@"file-data": @{@"_CFURLString": dirURL.absoluteString},
					@"arrangement": @2,
					@"displayas": @1,
					@"showas": @3
				}
			},
			@{
				@"tile-type": @"file-tile",
				@"tile-data": @{
					@"file-label": @"ReadMe",
					@"file-data": @{@"_CFURLString": fileURL.absoluteString}
				}
			},
			@{
				@"tile-type": @"url-tile",
				@"tile-data": @{
					@"label": @"Example",
					@"url": @{@"_CFURLString": webURL.absoluteString}
				}
			}
		]
	};
	model.pluginsByPath = @{pinnedAppPath: @[pluginItem]};
	model.recentsByBundle = @{@"com.example.pinned": @[docURL]};
	model.managedSpaces = @[@{
		@"Current Space": @{@"uuid": @"S1", @"type": @0, @"id64": @1},
		@"Spaces": @[
			@{@"uuid": @"S1", @"type": @0, @"id64": @1},
			@{@"uuid": @"S2", @"type": @0, @"id64": @2}
		]
	}];
	[model refresh];

	menu = [model contextMenuForItem:pinnedURL.absoluteString];
	check_that(menuItemAt(menu, @"PluginAction") != nil &&
	    menuItemAt(menu, @"RecentPinned.txt") != nil &&
	    menuItemAt(menu, @"Options") != nil &&
	    menuItemAt(menu, @"Open") != nil &&
	    menuItemAt(menu, @"Show All Windows") == nil &&
	    menuItemAt(menu, @"Hide") == nil &&
	    menuItemAt(menu, @"Quit") == nil,
	    "non-running app shows plugin items, recents, Options, Open only");
	options = menuItemAt(menu, @"Options").submenu;
	item = menuItemAt(options, @"Remove from Dock");
	check_that(item != nil, "persistent app has Remove from Dock");
	invokeMenuItem(item);
	check_that(!model.lastKeptFlag && [model.lastKeptURL isEqual:pinnedURL],
	    "Remove from Dock calls setKept:NO");

	check_that([model contextMenuForItem:@"persistent-apps:spacer:1234"] == nil,
	    "spacer returns nil menu");

	menu = [model contextMenuForItem:dirURL.absoluteString];
	check_that(menuItemAt(menu, @"Sort by") != nil &&
	    menuItemAt(menu, @"Date Added").state == NSControlStateValueOn &&
	    menuItemAt(menu, @"Name").state == NSControlStateValueOff &&
	    menuItemAt(menu, @"Display as") != nil &&
	    menuItemAt(menu, @"Folder").state == NSControlStateValueOn &&
	    menuItemAt(menu, @"View content as") != nil &&
	    menuItemAt(menu, @"List").state == NSControlStateValueOn &&
	    menuItemAt(menu, @"Open \u201cDocsFolder\u201d") != nil,
	    "directory tile exposes Sort by / Display as / View content as / Open");
	invokeMenuItem(menuItemAt(menu, @"Name"));
	check_that([model.lastOtherKey isEqual:@"arrangement"] &&
	    [model.lastOtherValue isEqual:@1] && [model.lastOtherURL isEqual:dirURL],
	    "directory sort click calls setOtherOption:value:forURL:");
	options = menuItemAt(menu, @"Options").submenu;
	check_that(options != nil && menuItemAt(options, @"Show in Finder") != nil &&
	    menuItemAt(options, @"Remove from Dock") != nil,
	    "directory Options has Remove from Dock and Show in Finder");
	invokeMenuItem(menuItemAt(options, @"Remove from Dock"));
	check_that([model.lastRemovedOtherURL isEqual:dirURL],
	    "directory Remove from Dock calls removeOtherURL:");

	menu = [model contextMenuForItem:fileURL.absoluteString];
	options = menuItemAt(menu, @"Options").submenu;
	check_that(options != nil &&
	    menuItemAt(options, @"Remove from Dock") != nil &&
	    menuItemAt(options, @"Open at Login") != nil &&
	    menuItemAt(options, @"Show in Finder") != nil &&
	    menuItemAt(menu, @"Open \u201cReadMe\u201d") != nil,
	    "file tile has Options submenu and Open item");

	menu = [model contextMenuForItem:webURL.absoluteString];
	item = menuItemAt(menu, @"Remove from Dock");
	check_that(item != nil && menuItemAt(menu, @"Options") == nil &&
	    menuItemAt(menu, @"Open") != nil,
	    "url tile has top-level Remove from Dock and Open");
	invokeMenuItem(item);
	check_that([model.lastRemovedOtherURL isEqual:webURL],
	    "url Remove from Dock calls removeOtherURL:");
}

int main(void) {
	@autoreleasepool {
		NSApplication *app = [NSApplication sharedApplication];
		app.activationPolicy = NSApplicationActivationPolicyProhibited;
		test_app_menu_c_helpers();
		test_window_and_space_c_helpers();
		test_copy_app_menu_decoding_and_dispatch();
		test_fallback_windows_and_hidden_and_unresponsive();
		test_finder_options_and_relaunch();
		test_non_running_and_other_items();
	}
	return check_finish("dock-menu");
}
