/* Own-process status-window release and reconstruction probe. */
#import <AppKit/AppKit.h>
#include <dlfcn.h>
#include <mach-o/loader.h>

#include "probe-helpers.h"
#include "../src/menubar/appkit-method.h"
#include "../src/menubar/skylight-build.h"

@interface StatusProbeAction : NSObject
@property unsigned presses;
- (void)press:(id)sender;
@end

@implementation StatusProbeAction
- (void)press:(id)sender { (void)sender; ++_presses; }
@end

static void require(int value, const char *message)
{
	if (!value) @throw [NSException exceptionWithName:@"StatusWindowProbe" reason:@(message) userInfo:nil];
}

static NSString *prefixHash(IMP implementation)
{
	unsigned char digest[CC_SHA256_DIGEST_LENGTH];
	char hex[CC_SHA256_DIGEST_LENGTH * 2 + 1];
	size_t i;

	CC_SHA256(ptrauth_strip((void *)implementation, ptrauth_key_function_pointer), 16, digest);
	for (i = 0; i < sizeof(digest); i++) snprintf(hex + 2 * i, 3, "%02x", digest[i]);
	return @(hex);
}

static Method checkMethod(Class cls, const char *sel, const char *enc, const char *want, const char *m1, const char *m2, NSString **out)
{
	Method m = mak4_appkit_method(cls, sel, enc, 0);
	NSString *h;

	require(m != NULL, m1);
	h = prefixHash(method_getImplementation(m));
	require([h isEqual:@(want)], m2);
	if (out) *out = h;
	return m;
}

static Ivar registrationField(void)
{
	for (Class type = NSStatusItem.class; type; type = class_getSuperclass(type)) {
		unsigned count = 0, i;
		Ivar *fields = class_copyIvarList(type, &count), found = NULL;

		for (i = 0; i < count; ++i)
			if (ivar_getOffset(fields[i]) == 8 && ivar_getTypeEncoding(fields[i])[0] == '@') found = fields[i];
		free(fields);
		if (found) return found;
	}
	return NULL;
}

int main(void)
{
	@autoreleasepool {
		NSStatusItem *item = nil;

		@try {
			Method initialize, attach;
			NSString *hash, *wakeHash;
			StatusProbeAction *target;
			NSStatusBarButton *button, *afterGetter;
			Ivar registration, windowField;
			__weak NSWindow *weakOriginal = nil;
			NSInteger originalNumber = 0, newNumber;
			int windowStillListed = 0, windowVisible = 0, registrationCleared = 0, i;
			int listedAfterClose, originalStillAlive, actionSurvives, actionRegisters, getterRegisters;
			int publicWake, nativeWake, newListed, actionAfterWake;
			BOOL appListsOriginal;
			Class windowClass;
			id replacement;
			NSWindow *newWindow;
			NSDictionary *result;
			NSData *data;

			[NSApplication sharedApplication];
			[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
			[NSApp finishLaunching];
			checkMethod(NSStatusItem.class, "_uninstall", "v16@0:8", "38bcb13f72f538f64686dd080e835e7dfab4c04de7543c2757b61bfd06282b87",
			    "unsupported AppKit status uninstall ABI/UUID", "status uninstall instruction mismatch", &hash);
			checkMethod(NSStatusItem.class, "_wakeStatusItem", "v16@0:8", "e18de28eeb4c5f23a6d681cab26c317ade3a5333a416d016e8cae843ea184813",
			    "unsupported AppKit status wake ABI/UUID", "status wake instruction mismatch", &wakeHash);
			@autoreleasepool { item = [NSStatusBar.systemStatusBar statusItemWithLength:NSVariableStatusItemLength]; }
			target = [StatusProbeAction new];
			button = item.button;
			button.title = @"mak4 probe";
			button.target = target;
			button.action = @selector(press:);
			registration = registrationField();
			require(registration != NULL, "status registration field not identified");
			require(object_getIvar(item, registration) != nil, "status registration absent before uninstall");
			windowField = class_getInstanceVariable(NSStatusItem.class, "_fWindow");
			@autoreleasepool {
				static const uint32_t releasePrefix[] = {0xd503237f, 0xa9be4ff4, 0xa9017bfd, 0x910043fd};
				NSWindow *original = button.window;
				Method removeWindow;
				void *releaseSymbol, *connectionSymbol;

				weakOriginal = original;
				originalNumber = original.windowNumber;
				require(originalNumber > 0 && probe_window_info(originalNumber, NULL) == 1, "native status window missing before uninstall");
				[button performClick:nil];
				require(target.presses == 1, "baseline button action failed");
				msg_void(item, "_uninstall");
				windowStillListed = probe_window_info(originalNumber, NULL) == 1;
				windowVisible = original.visible;
				registrationCleared = object_getIvar(item, registration) == nil;
				[button removeFromSuperview];
				original.contentView = nil;
				require(windowField && ivar_getOffset(windowField) == 32, "unexpected status window field");
				removeWindow = checkMethod(NSApplication.class, "_removeWindow:", "v24@0:8@16",
				    "65d7ba44b98e055e8cb254eb402005b0767118df7b265a5f74aa2b83bd1ee869",
				    "unsupported application window removal", "window removal instruction mismatch", NULL);
				((void (*)(id, SEL, id))objc_msgSend)(NSApp, method_getName(removeWindow), original);
				releaseSymbol = dlsym(RTLD_DEFAULT, "SLSReleaseWindow");
				connectionSymbol = dlsym(RTLD_DEFAULT, "SLSMainConnectionID");
				require(mak4_skylight_build(releaseSymbol) && mak4_skylight_build(connectionSymbol), "unsupported SkyLight release");
				require(!memcmp(ptrauth_strip(releaseSymbol, ptrauth_key_function_pointer), releasePrefix, sizeof(releasePrefix)), "unsupported release instructions");
				((int (*)(uint32_t, uint32_t))releaseSymbol)(((uint32_t (*)(void))connectionSymbol)(), (uint32_t)originalNumber);
				object_setIvar(item, windowField, nil);
				original = nil;
			}
			for (i = 0; i < 10; ++i) [NSRunLoop.mainRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.02]];
			listedAfterClose = probe_window_info(originalNumber, NULL) == 1;
			originalStillAlive = weakOriginal != nil;
			appListsOriginal = [NSApp.windows containsObject:weakOriginal];
			[button performClick:nil];
			actionSurvives = target.presses == 2;
			actionRegisters = object_getIvar(item, registration) != nil;
			afterGetter = item.button;
			getterRegisters = object_getIvar(item, registration) != nil;
			item.visible = NO;
			item.visible = YES;
			publicWake = object_getIvar(item, registration) != nil;
			windowClass = objc_getClass("NSStatusBarWindow");
			initialize = checkMethod(windowClass, "initForStatusItem:", "@24@0:8@16",
			    "8bd84b2e6eded6657387b1a8dd73902edec0552b37c5ba1214d5e9c76188b296",
			    "unsupported status window initializer", "window initializer instruction mismatch", NULL);
			replacement = ((id (*)(id, SEL, id))objc_msgSend)([windowClass alloc], method_getName(initialize), item);
			require(replacement != nil, "status window initializer failed");
			object_setIvar(item, windowField, replacement);
			attach = checkMethod(windowClass, "setStatusBarView:", "v24@0:8@16",
			    "3d6495cb095f35452c11c0c33ea099bf558dd40c7ad73cbe346c520e775472d7",
			    "unsupported status view attachment", "view attachment instruction mismatch", NULL);
			((void (*)(id, SEL, id))objc_msgSend)(replacement, method_getName(attach), button);
			msg_void(item, "_wakeStatusItem");
			nativeWake = object_getIvar(item, registration) != nil;
			newWindow = replacement;
			newNumber = newWindow.windowNumber;
			newListed = newNumber > 0 && probe_window_info(newNumber, NULL) == 1;
			[button performClick:nil];
			actionAfterWake = target.presses == 3;
			require(windowStillListed && listedAfterClose && originalStillAlive && nativeWake && newListed &&
			    newNumber != originalNumber && item.button.window == newWindow && actionAfterWake,
			    "status window lifecycle observations changed");
			result = @{
				@"appKitUUID": @"61f710be91323cc2883d066365fba1ad", @"uninstallAddress": @"0x1845712f8",
				@"instructionPrefixBytes": @16, @"instructionPrefixSHA256": hash,
				@"wakeAddress": @"0x184570110", @"wakeInstructionPrefixSHA256": wakeHash,
				@"nativeWindowStillListedAfterUninstall": @(windowStillListed),
				@"nativeWindowVisibleAfterUninstall": @(windowVisible),
				@"nativeWindowStillListedAfterRelease": @(listedAfterClose),
				@"wokenWindowNumber": @(newNumber), @"wokenWindowListed": @(newListed),
				@"originalWindowNumber": @(originalNumber), @"originalWindowObjectAlive": @(originalStillAlive),
				@"applicationListsOriginal": @(appListsOriginal),
				@"buttonWindowRestored": @(item.button.window == newWindow), @"actionAfterWake": @(actionAfterWake),
				@"registrationFieldCleared": @(registrationCleared), @"registrationField": @(ivar_getName(registration)),
				@"retainedButtonActionSurvives": @(actionSurvives), @"buttonIdentitySurvives": @(afterGetter == button),
				@"retainedButtonActionRegisters": @(actionRegisters), @"buttonGetterRegisters": @(getterRegisters),
				@"publicVisibilityRestoresRegistration": @(publicWake), @"nativeWakeRestoresRegistration": @(nativeWake),
				@"retirementEstablished": @NO
			};
			data = [NSJSONSerialization dataWithJSONObject:result options:NSJSONWritingPrettyPrinted | NSJSONWritingSortedKeys error:nil];
			fwrite(data.bytes, 1, data.length, stdout);
			fputc('\n', stdout);
			return 0;
		} @catch (NSException *error) {
			fprintf(stderr, "ERROR: %s\n", error.reason.UTF8String);
			return 1;
		} @finally {
			if (item) [NSStatusBar.systemStatusBar removeStatusItem:item];
		}
	}
}
