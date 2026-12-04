/* Own-process probe: native status teardown, action survival and wake. */
#include <CommonCrypto/CommonDigest.h>
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/menubar/appkit-method.h"
#include "../src/objc.h"
#include "probe-helpers.h"

enum {
	POLICY_PROHIBITED = 2L,
	JSON_WRITE_PRETTY_SORTED = 3UL
};

static unsigned presses;

static void
press_imp(id self, SEL sel, id sender)
{
	(void)self;
	(void)sel;
	(void)sender;
	++presses;
}

static void
prefix_hash(IMP implementation, char hex[CC_SHA256_DIGEST_LENGTH * 2 + 1])
{
	unsigned char digest[CC_SHA256_DIGEST_LENGTH];
	size_t i;

	CC_SHA256(ptrauth_strip((void *)implementation,
	                        ptrauth_key_function_pointer),
	          16, digest);
	for (i = 0; i < sizeof(digest); i++)
		snprintf(hex + 2 * i, 3, "%02x", digest[i]);
}

static Ivar
registration_field(void)
{
	Class type;

	for (type = objc_getClass("NSStatusItem"); type;
	     type = class_getSuperclass(type)) {
		unsigned count = 0, i;
		Ivar *fields = class_copyIvarList(type, &count), found = NULL;

		for (i = 0; i < count; ++i)
			if (ivar_getOffset(fields[i]) == 8 &&
			    ivar_getTypeEncoding(fields[i])[0] == '@')
				found = fields[i];
		free(fields);
		if (found)
			return found;
	}
	return NULL;
}

#define REQUIRE_OR(cond, msg)            \
        do {                             \
                if (!(cond)) {           \
                        err_msg = (msg); \
                        goto fail;       \
                }                        \
        } while (0)

int
main(void)
{
	void *pool = objc_autoreleasePoolPush();
	Class action_cls;
	Method uninstall, wake;
	char hash[CC_SHA256_DIGEST_LENGTH * 2 + 1];
	char wake_hash[CC_SHA256_DIGEST_LENGTH * 2 + 1];
	const char *err_msg = NULL;
	id app, bar, item = nil, target, button, after_getter, original;
	id result, data;
	Ivar reg;
	long original_number;
	int window_still_listed, window_visible, reg_cleared, action_survives;
	int action_registers, getter_registers, public_wake, native_wake;
	int rc = 1;

	app = MSG(id, CLS("NSApplication"), "sharedApplication");
	MSG1(BOOL, app, "setActivationPolicy:", long, POLICY_PROHIBITED);
	MSG(void, app, "finishLaunching");
	uninstall = mak4_appkit_method(objc_getClass("NSStatusItem"),
	                               "_uninstall", "v16@0:8", 0);
	REQUIRE_OR(uninstall != NULL,
	           "unsupported AppKit status uninstall ABI/UUID");
	prefix_hash(method_getImplementation(uninstall), hash);
	REQUIRE_OR(
		!strcmp(hash,
		        "38bcb13f72f538f64686dd080e835e7dfab4c04de7543c2757b6"
		        "1bfd06282b87"),
		"status uninstall instruction mismatch");
	wake = mak4_appkit_method(objc_getClass("NSStatusItem"),
	                          "_wakeStatusItem", "v16@0:8", 0);
	REQUIRE_OR(wake != NULL, "unsupported AppKit status wake ABI/UUID");
	prefix_hash(method_getImplementation(wake), wake_hash);
	REQUIRE_OR(
		!strcmp(wake_hash,
		        "e18de28eeb4c5f23a6d681cab26c317ade3a5333a416d016e8ca"
		        "e843ea184813"),
		"status wake instruction mismatch");
	bar = MSG(id, CLS("NSStatusBar"), "systemStatusBar");
	item = MSG1(id, bar, "statusItemWithLength:", CGFloat, -1.0);
	action_cls = objc_allocateClassPair(objc_getClass("NSObject"),
	                                    "StatusProbeAction", 0);
	class_addMethod(action_cls, sel_registerName("press:"), (IMP)press_imp,
	                "v24@0:8@16");
	objc_registerClassPair(action_cls);
	target = MSG(id, MSG(id, (id)action_cls, "new"), "autorelease");
	button = MSG(id, item, "button");
	MSG1(void, button, "setTitle:", id, STR("mak4 probe"));
	MSG1(void, button, "setTarget:", id, target);
	MSG1(void, button, "setAction:", SEL, sel_registerName("press:"));
	reg = registration_field();
	REQUIRE_OR(reg != NULL, "status registration field not identified");
	REQUIRE_OR(object_getIvar(item, reg) != nil,
	           "status registration absent before uninstall");
	original = MSG(id, button, "window");
	original_number = MSG(long, original, "windowNumber");
	REQUIRE_OR(original_number > 0 &&
	                   probe_window_info(original_number, NULL) == 1,
	           "native status window missing before uninstall");
	MSG1(void, button, "performClick:", id, nil);
	REQUIRE_OR(presses == 1, "baseline button action failed");
	msg_void(item, "_uninstall");
	window_still_listed = probe_window_info(original_number, NULL) == 1;
	window_visible = MSG(BOOL, original, "isVisible");
	reg_cleared = object_getIvar(item, reg) == nil;
	MSG1(void, button, "performClick:", id, nil);
	action_survives = presses == 2;
	action_registers = object_getIvar(item, reg) != nil;
	after_getter = MSG(id, item, "button");
	getter_registers = object_getIvar(item, reg) != nil;
	MSG1(void, item, "setVisible:", BOOL, NO);
	MSG1(void, item, "setVisible:", BOOL, YES);
	public_wake = object_getIvar(item, reg) != nil;
	msg_void(item, "_wakeStatusItem");
	native_wake = object_getIvar(item, reg) != nil;
	result = MSG(id, CLS("NSMutableDictionary"), "dictionary");
	mak4_put(result, "appKitUUID",
	         STR("61f710be91323cc2883d066365fba1ad"));
	mak4_put(result, "uninstallAddress", STR("0x1845712f8"));
	mak4_put(result, "instructionPrefixBytes", mak4_integer(16));
	mak4_put(result, "instructionPrefixSHA256", STR(hash));
	mak4_put(result, "wakeAddress", STR("0x184570110"));
	mak4_put(result, "wakeInstructionPrefixSHA256", STR(wake_hash));
	mak4_put(result, "nativeWindowStillListedAfterUninstall",
	         mak4_integer(window_still_listed));
	mak4_put(result, "nativeWindowVisibleAfterUninstall",
	         mak4_integer(window_visible));
	mak4_put(result, "registrationFieldCleared",
	         mak4_integer(reg_cleared));
	mak4_put(result, "registrationField", STR(ivar_getName(reg)));
	mak4_put(result, "retainedButtonActionSurvives",
	         mak4_integer(action_survives));
	mak4_put(result, "buttonIdentitySurvives",
	         mak4_integer(after_getter == button));
	mak4_put(result, "retainedButtonActionRegisters",
	         mak4_integer(action_registers));
	mak4_put(result, "buttonGetterRegisters",
	         mak4_integer(getter_registers));
	mak4_put(result, "publicVisibilityRestoresRegistration",
	         mak4_integer(public_wake));
	mak4_put(result, "nativeWakeRestoresRegistration",
	         mak4_integer(native_wake));
	mak4_put(result, "retirementEstablished", mak4_boolean(0));
	data = MSG3(id, CLS("NSJSONSerialization"),
	            "dataWithJSONObject:options:error:", id, result,
	            unsigned long, JSON_WRITE_PRETTY_SORTED, id *, NULL);
	if (data) {
		fwrite(MSG(const void *, data, "bytes"), 1,
		       MSG(unsigned long, data, "length"), stdout);
		fputc('\n', stdout);
	}
	rc = 0;
fail:
	if (err_msg)
		fprintf(stderr, "ERROR: %s\n", err_msg);
	if (item)
		MSG1(void, MSG(id, CLS("NSStatusBar"), "systemStatusBar"),
		     "removeStatusItem:", id, item);
	objc_autoreleasePoolPop(pool);
	return rc;
}
