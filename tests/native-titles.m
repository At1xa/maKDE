#import <AppKit/AppKit.h>
#import <objc/message.h>
#import <objc/runtime.h>
#include <stdio.h>

#include "../src/menubar/native-titles.h"
#include "../src/menubar/appkit-method.h"

static unsigned actions;

@interface NativeTitleAction : NSObject
- (void)invoke:(id)sender;
@end
@implementation NativeTitleAction
- (void)invoke:(id)sender
{
	(void)sender;
	++actions;
}
@end

static void
require(int value, const char *message)
{
	if (!value)
		@throw [NSException exceptionWithName:@"test" reason:@(message)
		    userInfo:nil];
}

static id
object(id owner, const char *name)
{
	return ((id (*)(id, SEL))objc_msgSend)(owner, sel_registerName(name));
}

static void
perform(id owner, const char *name)
{
	((void (*)(id, SEL))objc_msgSend)(owner, sel_registerName(name));
}

static void
checkdisplay(id host, uint32_t displayid, NSRect frame)
{
	require(((uint32_t (*)(id, SEL))objc_msgSend)(host,
	    sel_registerName("displayID")) == displayid, "menu bar display changed");
	require(NSEqualRects(((NSRect (*)(id, SEL))objc_msgSend)(host,
	    @selector(frame)), frame), "menu bar frame changed");
	require(NSEqualRects(((NSRect (*)(id, SEL))objc_msgSend)(host,
	    sel_registerName("apertureFrame")), NSZeroRect), "menu bar aperture changed");
	require(!((BOOL (*)(id, SEL))objc_msgSend)(host,
	    sel_registerName("isRTL")), "menu bar layout direction changed");
}

static int
test_remote(void)
{
	NativeTitleAction *target;
	NSMenu *menu;
	NSMenuItem *item, *action;
	id impl;
	unsigned cycle, i;
	unsigned long base_blocked, base_pubs;

	[NSApplication sharedApplication];
	[NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
	[NSApp finishLaunching];
	target = [NativeTitleAction new];
	menu = [NSMenu new];
	menu.autoenablesItems = NO;
	item = [menu addItemWithTitle:@"File" action:nil keyEquivalent:@""];
	item.submenu = [[NSMenu alloc] initWithTitle:@"File"];
	item.submenu.autoenablesItems = NO;
	action = [item.submenu addItemWithTitle:@"Action"
	    action:@selector(invoke:) keyEquivalent:@"a"];
	action.target = target;
	NSApp.mainMenu = menu;
	impl = object(objc_getClass("NSMenuBarPresentationInstance"),
	    "menuBarImpl");
	require(impl != nil && [impl isKindOfClass:
	    objc_getClass("NSRemoteMenuBarImpl")],
	    "expected NSRemoteMenuBarImpl under -NSMenuEnableOutOfProcessMenus");
	require(mak4_native_titles_admitted(0), "unsupported remote AppKit");
	/* Prime AppKit's out-of-process key-equivalent lookup once before retirement. */
	[menu performKeyEquivalent:[NSEvent keyEventWithType:NSEventTypeKeyDown
	    location:NSZeroPoint modifierFlags:NSEventModifierFlagCommand
	    timestamp:0 windowNumber:0 context:nil characters:@"a"
	    charactersIgnoringModifiers:@"a" isARepeat:NO keyCode:0]];
	actions = 0;
	for (cycle = 0; cycle < 2; ++cycle) {
		base_blocked = mak4_native_titles_blocked();
		base_pubs = mak4_native_titles_publications();
		require(mak4_native_titles_start(),
		    "remote title retirement failed");
		@try {
			require(mak4_native_titles_admitted(1),
			    "remote hooks not retained");
			require(mak4_native_titles_active(),
			    "remote titles not active");
			require(mak4_native_titles_blocked() > base_blocked &&
			    mak4_native_titles_publications() > base_pubs,
			    "remote menu items were not cleared");
			require(!mak4_native_titles_windows(),
			    "remote mode reported native windows");
			for (i = 0; i < 2; ++i) {
				NSEvent *key;

				item.title = [NSString stringWithFormat:
				    @"File %u/%u", cycle, i];
				[menu update];
				perform(impl, "setAsMainMenuBar");
				require(NSApp.mainMenu == menu &&
				    menu.itemArray.firstObject == item,
				    "remote menu model changed");
				[NSApp sendAction:action.action
				    to:action.target from:action];
				key = [NSEvent keyEventWithType:NSEventTypeKeyDown
				    location:NSZeroPoint
				    modifierFlags:NSEventModifierFlagCommand
				    timestamp:0 windowNumber:0 context:nil
				    characters:@"a"
				    charactersIgnoringModifiers:@"a"
				    isARepeat:NO keyCode:0];
				require([menu performKeyEquivalent:key],
				    "remote shortcut failed");
			}
		} @finally {
			mak4_native_titles_restore();
		}
		require(!mak4_native_titles_active(),
		    "remote titles stayed active after restore");
	}
	require(actions == 8, "remote actions or shortcuts lost");
	puts("PASS: NSRemoteMenuBarImpl retirement/restoration and menu actions preserved");
	return 0;
}

int
main(int argc, char **argv)
{
	@autoreleasepool {
		@try {
			NativeTitleAction *target;
			NSMenu *menu;
			NSMenuItem *item, *action;
			Class display;
			SEL initializer;
			NSScreen *screen;
			NSRect frame;
			id impl, host;
			uint32_t displayid;
			unsigned cycle, i;

			for (int a = 1; a < argc; a++)
				if (!strcmp(argv[a], "--remote"))
					return test_remote();

			[NSApplication sharedApplication];
			[NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
			require(mak4_native_titles_admitted(0), "unsupported AppKit");
			target = [NativeTitleAction new];
			menu = [NSMenu new];
			menu.autoenablesItems = NO;
			item = [menu addItemWithTitle:@"File" action:nil keyEquivalent:@""];
			item.submenu = [[NSMenu alloc] initWithTitle:@"File"];
			item.submenu.autoenablesItems = NO;
			action = [item.submenu addItemWithTitle:@"Action"
			    action:@selector(invoke:) keyEquivalent:@"a"];
			action.target = target;
			NSApp.mainMenu = menu;
			impl = object(objc_getClass("NSMenuBarPresentationInstance"),
			    "menuBarImpl");
			require(impl != nil, "no native menu implementation");
			display = objc_getClass("NSMenuBarLocalDisplayWindow");
			initializer = sel_registerName("initWithImpl:display:frame:aperture:isRTL:");
			require(mak4_appkit_method(display, sel_getName(initializer),
			    "@96@0:8@16I24{CGRect={CGPoint=dd}{CGSize=dd}}28"
			    "{CGRect={CGPoint=dd}{CGSize=dd}}60B92", 0) != NULL,
			    "unsupported native display ABI");
			screen = NSScreen.mainScreen;
			displayid = [screen.deviceDescription[@"NSScreenNumber"] unsignedIntValue];
			frame = NSMakeRect(0, 0, NSWidth(screen.frame), menu.menuBarHeight);
			host = ((id (*)(id, SEL, id, uint32_t, NSRect, NSRect, BOOL))objc_msgSend)(
			    [display alloc], initializer, impl, displayid, frame, NSZeroRect, NO);
			require([object(host, "replicantWindows") count] == 4,
			    "missing baseline title windows");
			checkdisplay(host, displayid, frame);
			for (cycle = 0; cycle < 2; ++cycle) {
				require(mak4_native_titles_start(), "title retirement failed");
				@try {
					mak4_native_titles_retire(host);
					require(!mak4_native_titles_windows(), "title windows survived");
					for (i = 0; i < 2; ++i) {
						NSEvent *key;

						item.title = [NSString stringWithFormat:@"File %u/%u", cycle, i];
						[menu update];
						perform(host, "_reconfigDisplay");
						require(![object(host, "replicantWindows") count],
						    "display change recreated title windows");
						require(NSApp.mainMenu == menu && menu.itemArray.firstObject == item,
						    "original menu model changed");
						[NSApp sendAction:action.action to:action.target from:action];
						key = [NSEvent keyEventWithType:NSEventTypeKeyDown
						    location:NSZeroPoint modifierFlags:NSEventModifierFlagCommand
						    timestamp:0 windowNumber:0 context:nil characters:@"a"
						    charactersIgnoringModifiers:@"a" isARepeat:NO keyCode:0];
						require([menu performKeyEquivalent:key], "shortcut failed");
						checkdisplay(host, displayid, frame);
					}
				} @finally {
					mak4_native_titles_restore();
				}
				require([object(host, "replicantWindows") count] == 4,
				    "title windows not restored");
				checkdisplay(host, displayid, frame);
			}
			require(actions == 8, "actions or shortcuts lost");
			perform(host, "_removeAllReplicants");
			{
				NSTask *remote = [NSTask new];

				remote.executableURL = [NSURL fileURLWithPath:
				    @(argv[0])];
				remote.arguments = @[@"--remote",
				    @"-NSMenuEnableOutOfProcessMenus", @"YES"];
				require([remote launchAndReturnError:nil],
				    "cannot launch remote titles check");
				[remote waitUntilExit];
				require(remote.terminationStatus == 0,
				    "remote titles check failed");
			}
			puts("PASS: repeated title retirement/restoration and menu changes; "
			    "display configuration and menu actions preserved");
			return 0;
		} @catch (NSException *error) {
			mak4_native_titles_restore();
			fprintf(stderr, "FAIL: %s\n", error.reason.UTF8String);
			return 1;
		}
	}
}
