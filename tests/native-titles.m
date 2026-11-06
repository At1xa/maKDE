#import <AppKit/AppKit.h>
#import <objc/message.h>
#import <objc/runtime.h>
#include <ptrauth.h>
#include <stdio.h>
#include <string.h>

#include "../src/menubar/native-titles.h"
#include "../src/menubar/appkit-method.h"

static unsigned actions;
static NSArray *bars;
static NSDictionary *policy;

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
capture(id owner, SEL selector, NSArray *settings, NSDictionary *global)
{
	(void)owner;
	(void)selector;
	bars = [settings copy];
	policy = [global copy];
}

static void
publication(void)
{
	Method method;
	IMP original;
	void *address;
	void (*publish)(id);

	/* AppKit 61f710be91323cc2883d066365fba1ad, admitted by start().
	 * The static builder at 0x184a7bc48 takes the presentation class.
	 * Capture its transaction setter without submitting test settings.
	 */
	method = mak4_appkit_method(objc_getClass("NSCGSSpace"),
	    "setMenuBarSettings:globalSettings:", "v32@0:8@16@24", 1);
	require(method && !strcmp(method_getTypeEncoding(method),
	    "v32@0:8@16@24"), "unsupported settings ABI");
	original = method_getImplementation(method);
	address = (char *)ptrauth_strip(original, ptrauth_key_function_pointer) +
	    (0x184a7bc48ULL - 0x18440229cULL);
	publish = ptrauth_sign_unauthenticated(address,
	    ptrauth_key_function_pointer, 0);
	bars = nil;
	policy = nil;
	method_setImplementation(method, (IMP)capture);
	@try {
		publish(objc_getClass("NSMenuBarPresentationInstance"));
	} @finally {
		method_setImplementation(method, original);
	}
	require(bars.count > 0 && policy.count > 0, "no native settings");
}

static void
checksettings(int native_sources)
{
	NSArray *keys = @[@"kSLMenuBarImageWindowLight",
	    @"kSLMenuBarImageWindowDark", @"kSLMenuBarInactiveImageWindowLight",
	    @"kSLMenuBarInactiveImageWindowDark"];

	for (NSDictionary *settings in bars) {
		for (NSString *key in keys) {
			require([settings[key] isKindOfClass:NSNumber.class],
			    "source-ID metadata missing");
			require(([settings[key] unsignedIntValue] != 0) == native_sources,
			    "title-source IDs differ from the native lifecycle");
		}
		require(settings[@"kSLMenuBarIsRevealedKey"] != nil &&
		    settings[@"kSLMenuBarRevealDurationKey"] != nil &&
		    settings[@"menuBarFlags"] != nil &&
		    settings[@"menuBarDisplayID"] != nil &&
		    settings[@"menuBarStatusBarAvailableSpace"] != nil,
		    "required menu policy or topology lost");
	}
}

int
main(void)
{
	@autoreleasepool {
		@try {
			NativeTitleAction *target;
			NSMenu *menu;
			NSMenuItem *item, *action;
			NSDictionary *baseline;
			Class display;
			Method initializer;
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
			display = objc_getClass("NSMenuBarDisplayWindow");
			initializer = class_getInstanceMethod(display,
			    sel_registerName("initWithImpl:onDisplay:"));
			require(initializer && !strcmp(method_getTypeEncoding(initializer),
			    "@28@0:8@16I24"), "unsupported native display ABI");
			displayid = [NSScreen.mainScreen.deviceDescription[@"NSScreenNumber"]
			    unsignedIntValue];
			host = ((id (*)(id, SEL, id, uint32_t))objc_msgSend)([display alloc],
			    sel_registerName("initWithImpl:onDisplay:"), impl, displayid);
			require([object(host, "replicantWindows") count] == 4,
			    "missing baseline title windows");
			publication();
			checksettings(1);
			baseline = policy;
			for (cycle = 0; cycle < 8; ++cycle) {
				require(mak4_native_titles_start(), "title retirement failed");
				@try {
					mak4_native_titles_retire(host);
					require(!mak4_native_titles_windows(), "title windows survived");
					for (i = 0; i < 16; ++i) {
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
						publication();
						checksettings(0);
						require([policy isEqual:baseline], "global menu policy changed");
					}
				} @finally {
					mak4_native_titles_restore();
				}
				require([object(host, "replicantWindows") count] == 4,
				    "title windows not restored");
				publication();
				checksettings(1);
				require([policy isEqual:baseline], "restored menu policy changed");
			}
			require(actions == 256, "actions or shortcuts lost");
			require(mak4_native_titles_blocked() >= 128, "recreation gate unused");
			require(mak4_native_titles_publications() >= 128,
			    "source-ID initialization unused");
			perform(host, "_removeAllReplicants");
			puts("PASS: eight title retirement/restoration cycles, 128 menu changes; "
			    "menu policy and actions preserved");
			return 0;
		} @catch (NSException *error) {
			mak4_native_titles_restore();
			fprintf(stderr, "FAIL: %s\n", error.reason.UTF8String);
			return 1;
		}
	}
}
