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

int
main(void)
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
