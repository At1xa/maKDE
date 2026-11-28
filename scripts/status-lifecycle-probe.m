/* Own-process probe: native status teardown, action survival and wake. */
#import <AppKit/AppKit.h>

#include "probe-helpers.h"
#include "../src/menubar/appkit-method.h"

@interface StatusProbeAction : NSObject
@property unsigned presses;
- (void)press:(id)sender;
@end

@implementation StatusProbeAction
- (void)press:(id)sender { (void)sender; ++_presses; }
@end

static void
require(int value, const char *message)
{
	if (!value)
		@throw [NSException exceptionWithName:@"StatusLifecycleProbe"
		    reason:@(message) userInfo:nil];
}

static NSString *
prefixHash(IMP implementation)
{
	unsigned char digest[CC_SHA256_DIGEST_LENGTH];
	char hex[CC_SHA256_DIGEST_LENGTH * 2 + 1];
	size_t i;

	CC_SHA256(ptrauth_strip((void *)implementation, ptrauth_key_function_pointer), 16, digest);
	for (i = 0; i < sizeof(digest); i++)
		snprintf(hex + 2 * i, 3, "%02x", digest[i]);
	return @(hex);
}

static Ivar
registrationField(void)
{
	Class type;

	for (type = NSStatusItem.class; type; type = class_getSuperclass(type)) {
		unsigned count = 0, i;
		Ivar *fields = class_copyIvarList(type, &count), found = NULL;

		for (i = 0; i < count; ++i)
			if (ivar_getOffset(fields[i]) == 8 && ivar_getTypeEncoding(fields[i])[0] == '@')
				found = fields[i];
		free(fields);
		if (found)
			return found;
	}
	return NULL;
}

int
main(void)
{
	@autoreleasepool {
		NSStatusItem *item = nil;

		@try {
			Method uninstall, wake;
			NSString *hash, *wakeHash;
			StatusProbeAction *target;
			NSStatusBarButton *button, *afterGetter;
			Ivar reg;
			NSWindow *original;
			NSInteger originalNumber;
			int windowStillListed, windowVisible, regCleared, actionSurvives;
			int actionRegisters, getterRegisters, publicWake, nativeWake;
			NSDictionary *result;
			NSData *data;

			[NSApplication sharedApplication];
			[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
			[NSApp finishLaunching];
			uninstall = mak4_appkit_method(NSStatusItem.class, "_uninstall", "v16@0:8", 0);
			require(uninstall != NULL, "unsupported AppKit status uninstall ABI/UUID");
			hash = prefixHash(method_getImplementation(uninstall));
			require([hash isEqual:@"38bcb13f72f538f64686dd080e835e7dfab4c04de7543c2757b61bfd06282b87"],
			    "status uninstall instruction mismatch");
			wake = mak4_appkit_method(NSStatusItem.class, "_wakeStatusItem", "v16@0:8", 0);
			require(wake != NULL, "unsupported AppKit status wake ABI/UUID");
			wakeHash = prefixHash(method_getImplementation(wake));
			require([wakeHash isEqual:@"e18de28eeb4c5f23a6d681cab26c317ade3a5333a416d016e8cae843ea184813"],
			    "status wake instruction mismatch");
			item = [NSStatusBar.systemStatusBar statusItemWithLength:NSVariableStatusItemLength];
			target = [StatusProbeAction new];
			button = item.button;
			button.title = @"mak4 probe";
			button.target = target;
			button.action = @selector(press:);
			reg = registrationField();
			require(reg != NULL, "status registration field not identified");
			require(object_getIvar(item, reg) != nil, "status registration absent before uninstall");
			original = button.window;
			originalNumber = original.windowNumber;
			require(originalNumber > 0 && probe_window_info(originalNumber, NULL) == 1,
			    "native status window missing before uninstall");
			[button performClick:nil];
			require(target.presses == 1, "baseline button action failed");
			msg_void(item, "_uninstall");
			windowStillListed = probe_window_info(originalNumber, NULL) == 1;
			windowVisible = original.visible;
			regCleared = object_getIvar(item, reg) == nil;
			[button performClick:nil];
			actionSurvives = target.presses == 2;
			actionRegisters = object_getIvar(item, reg) != nil;
			afterGetter = item.button;
			getterRegisters = object_getIvar(item, reg) != nil;
			item.visible = NO;
			item.visible = YES;
			publicWake = object_getIvar(item, reg) != nil;
			msg_void(item, "_wakeStatusItem");
			nativeWake = object_getIvar(item, reg) != nil;
			result = @{
				@"appKitUUID": @"61f710be91323cc2883d066365fba1ad",
				@"uninstallAddress": @"0x1845712f8",
				@"instructionPrefixBytes": @16,
				@"instructionPrefixSHA256": hash,
				@"wakeAddress": @"0x184570110",
				@"wakeInstructionPrefixSHA256": wakeHash,
				@"nativeWindowStillListedAfterUninstall": @(windowStillListed),
				@"nativeWindowVisibleAfterUninstall": @(windowVisible),
				@"registrationFieldCleared": @(regCleared),
				@"registrationField": @(ivar_getName(reg)),
				@"retainedButtonActionSurvives": @(actionSurvives),
				@"buttonIdentitySurvives": @(afterGetter == button),
				@"retainedButtonActionRegisters": @(actionRegisters),
				@"buttonGetterRegisters": @(getterRegisters),
				@"publicVisibilityRestoresRegistration": @(publicWake),
				@"nativeWakeRestoresRegistration": @(nativeWake),
				@"retirementEstablished": @NO
			};
			data = [NSJSONSerialization dataWithJSONObject:result
			    options:NSJSONWritingPrettyPrinted | NSJSONWritingSortedKeys error:nil];
			fwrite(data.bytes, 1, data.length, stdout);
			fputc('\n', stdout);
			return 0;
		} @catch (NSException *error) {
			fprintf(stderr, "ERROR: %s\n", error.reason.UTF8String);
			return 1;
		} @finally {
			if (item)
				[NSStatusBar.systemStatusBar removeStatusItem:item];
		}
	}
}
