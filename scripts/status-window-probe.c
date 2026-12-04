/* Own-process status-window release and reconstruction probe. */
#include <CommonCrypto/CommonDigest.h>
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dlfcn.h>
#include <mach-o/loader.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/menubar/appkit-method.h"
#include "../src/menubar/skylight-build.h"
#include "../src/objc.h"
#include "probe-helpers.h"

extern id objc_storeWeak(id *location, id obj);
extern void objc_destroyWeak(id *location);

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

static Method
check_method(Class cls, const char *sel, const char *enc, const char *want,
             const char *m1, const char *m2,
             char out[CC_SHA256_DIGEST_LENGTH * 2 + 1], const char **err_out)
{
	Method m = mak4_appkit_method(cls, sel, enc, 0);
	char h[CC_SHA256_DIGEST_LENGTH * 2 + 1];

	if (!m) {
		*err_out = m1;
		return NULL;
	}
	prefix_hash(method_getImplementation(m), h);
	if (strcmp(h, want) != 0) {
		*err_out = m2;
		return NULL;
	}
	if (out)
		memcpy(out, h, sizeof(h));
	return m;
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
	static const uint32_t release_prefix[] = { 0xd503237f, 0xa9be4ff4,
	                                           0xa9017bfd, 0x910043fd };
	void *pool = objc_autoreleasePoolPush();
	void *inner;
	Class action_cls, window_class;
	Method initialize, attach, remove_window;
	char hash[CC_SHA256_DIGEST_LENGTH * 2 + 1];
	char wake_hash[CC_SHA256_DIGEST_LENGTH * 2 + 1];
	const char *err_msg = NULL;
	id app, bar, item = nil, target, button, after_getter, loaded;
	id replacement, new_window, result, data, loop;
	id weak_original = nil;
	Ivar registration, window_field;
	long original_number = 0, new_number;
	int window_still_listed = 0, window_visible = 0;
	int registration_cleared = 0, i;
	int listed_after_close, original_still_alive, action_survives;
	int action_registers, getter_registers, public_wake, native_wake;
	int new_listed, action_after_wake, app_lists_original;
	int rc = 1;

	app = MSG(id, CLS("NSApplication"), "sharedApplication");
	MSG1(BOOL, app, "setActivationPolicy:", long, POLICY_PROHIBITED);
	MSG(void, app, "finishLaunching");
	if (!check_method(
		    objc_getClass("NSStatusItem"), "_uninstall", "v16@0:8",
		    "38bcb13f72f538f64686dd080e835e7dfab4c04de7543c2757b6"
		    "1bfd06282b87",
		    "unsupported AppKit status uninstall ABI/UUID",
		    "status uninstall instruction mismatch", hash, &err_msg))
		goto fail;
	if (!check_method(
		    objc_getClass("NSStatusItem"), "_wakeStatusItem",
		    "v16@0:8",
		    "e18de28eeb4c5f23a6d681cab26c317ade3a5333a416d016e8ca"
		    "e843ea184813",
		    "unsupported AppKit status wake ABI/UUID",
		    "status wake instruction mismatch", wake_hash, &err_msg))
		goto fail;
	bar = MSG(id, CLS("NSStatusBar"), "systemStatusBar");
	inner = objc_autoreleasePoolPush();
	item = MSG1(id, bar, "statusItemWithLength:", CGFloat, -1.0);
	if (item)
		CFRetain(item);
	objc_autoreleasePoolPop(inner);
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
	registration = registration_field();
	REQUIRE_OR(registration != NULL,
	           "status registration field not identified");
	REQUIRE_OR(object_getIvar(item, registration) != nil,
	           "status registration absent before uninstall");
	window_field = class_getInstanceVariable(objc_getClass("NSStatusItem"),
	                                         "_fWindow");
	inner = objc_autoreleasePoolPush();
	{
		id original = MSG(id, button, "window");
		void *release_sym, *conn_sym;

		objc_storeWeak(&weak_original, original);
		original_number = MSG(long, original, "windowNumber");
		if (original_number <= 0 ||
		    probe_window_info(original_number, NULL) != 1) {
			err_msg = "native status window missing before "
				  "uninstall";
			objc_autoreleasePoolPop(inner);
			goto fail;
		}
		MSG1(void, button, "performClick:", id, nil);
		if (presses != 1) {
			err_msg = "baseline button action failed";
			objc_autoreleasePoolPop(inner);
			goto fail;
		}
		msg_void(item, "_uninstall");
		window_still_listed =
			probe_window_info(original_number, NULL) == 1;
		window_visible = MSG(BOOL, original, "isVisible");
		registration_cleared =
			object_getIvar(item, registration) == nil;
		MSG(void, button, "removeFromSuperview");
		MSG1(void, original, "setContentView:", id, nil);
		if (!window_field || ivar_getOffset(window_field) != 32) {
			err_msg = "unexpected status window field";
			objc_autoreleasePoolPop(inner);
			goto fail;
		}
		remove_window = check_method(
			objc_getClass("NSApplication"),
			"_removeWindow:", "v24@0:8@16",
			"65d7ba44b98e055e8cb254eb402005b0767118df7b265a5f74aa"
			"2b83bd1ee869",
			"unsupported application window removal",
			"window removal instruction mismatch", NULL, &err_msg);
		if (!remove_window) {
			objc_autoreleasePoolPop(inner);
			goto fail;
		}
		((void (*)(id, SEL, id))objc_msgSend)(
			app, method_getName(remove_window), original);
		release_sym = dlsym(RTLD_DEFAULT, "SLSReleaseWindow");
		conn_sym = dlsym(RTLD_DEFAULT, "SLSMainConnectionID");
		if (!mak4_skylight_build(release_sym) ||
		    !mak4_skylight_build(conn_sym)) {
			err_msg = "unsupported SkyLight release";
			objc_autoreleasePoolPop(inner);
			goto fail;
		}
		if (memcmp(ptrauth_strip(release_sym,
		                         ptrauth_key_function_pointer),
		           release_prefix, sizeof(release_prefix))) {
			err_msg = "unsupported release instructions";
			objc_autoreleasePoolPop(inner);
			goto fail;
		}
		((int (*)(uint32_t, uint32_t))release_sym)(
			((uint32_t (*)(void))conn_sym)(),
			(uint32_t)original_number);
		object_setIvar(item, window_field, nil);
	}
	objc_autoreleasePoolPop(inner);
	loop = MSG(id, CLS("NSRunLoop"), "mainRunLoop");
	for (i = 0; i < 10; ++i)
		MSG1(void, loop, "runUntilDate:", id,
		     MSG1(id, CLS("NSDate"),
		          "dateWithTimeIntervalSinceNow:", double, 0.02));
	listed_after_close = probe_window_info(original_number, NULL) == 1;
	loaded = objc_loadWeakRetained(&weak_original);
	original_still_alive = loaded != nil;
	app_lists_original = loaded && MSG1(BOOL, MSG(id, app, "windows"),
	                                    "containsObject:", id, loaded);
	if (loaded)
		CFRelease(loaded);
	MSG1(void, button, "performClick:", id, nil);
	action_survives = presses == 2;
	action_registers = object_getIvar(item, registration) != nil;
	after_getter = MSG(id, item, "button");
	getter_registers = object_getIvar(item, registration) != nil;
	MSG1(void, item, "setVisible:", BOOL, NO);
	MSG1(void, item, "setVisible:", BOOL, YES);
	public_wake = object_getIvar(item, registration) != nil;
	window_class = objc_getClass("NSStatusBarWindow");
	initialize = check_method(
		window_class, "initForStatusItem:", "@24@0:8@16",
		"8bd84b2e6eded6657387b1a8dd73902edec0552b37c5ba1214d5e9c76188b"
		"296",
		"unsupported status window initializer",
		"window initializer instruction mismatch", NULL, &err_msg);
	if (!initialize)
		goto fail;
	replacement = ((id (*)(id, SEL, id))objc_msgSend)(
		MSG(id, (id)window_class, "alloc"), method_getName(initialize),
		item);
	REQUIRE_OR(replacement != nil, "status window initializer failed");
	object_setIvar(item, window_field, replacement);
	attach = check_method(
		window_class, "setStatusBarView:", "v24@0:8@16",
		"3d6495cb095f35452c11c0c33ea099bf558dd40c7ad73cbe346c520e7754"
		"72d7",
		"unsupported status view attachment",
		"view attachment instruction mismatch", NULL, &err_msg);
	if (!attach)
		goto fail;
	((void (*)(id, SEL, id))objc_msgSend)(replacement,
	                                      method_getName(attach), button);
	msg_void(item, "_wakeStatusItem");
	native_wake = object_getIvar(item, registration) != nil;
	new_window = replacement;
	new_number = MSG(long, new_window, "windowNumber");
	new_listed =
		new_number > 0 && probe_window_info(new_number, NULL) == 1;
	MSG1(void, button, "performClick:", id, nil);
	action_after_wake = presses == 3;
	REQUIRE_OR(window_still_listed && listed_after_close &&
	                   original_still_alive && native_wake && new_listed &&
	                   new_number != original_number &&
	                   MSG(id, MSG(id, item, "button"), "window") ==
	                           new_window &&
	                   action_after_wake,
	           "status window lifecycle observations changed");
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
	mak4_put(result, "nativeWindowStillListedAfterRelease",
	         mak4_integer(listed_after_close));
	mak4_put(result, "wokenWindowNumber", mak4_integer(new_number));
	mak4_put(result, "wokenWindowListed", mak4_integer(new_listed));
	mak4_put(result, "originalWindowNumber",
	         mak4_integer(original_number));
	mak4_put(result, "originalWindowObjectAlive",
	         mak4_integer(original_still_alive));
	mak4_put(result, "applicationListsOriginal",
	         mak4_boolean(app_lists_original));
	mak4_put(result, "buttonWindowRestored",
	         mak4_integer(MSG(id, MSG(id, item, "button"), "window") ==
	                      new_window));
	mak4_put(result, "actionAfterWake", mak4_integer(action_after_wake));
	mak4_put(result, "registrationFieldCleared",
	         mak4_integer(registration_cleared));
	mak4_put(result, "registrationField", STR(ivar_getName(registration)));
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
	objc_destroyWeak(&weak_original);
	if (item) {
		MSG1(void, MSG(id, CLS("NSStatusBar"), "systemStatusBar"),
		     "removeStatusItem:", id, item);
		CFRelease(item);
	}
	objc_autoreleasePoolPop(pool);
	return rc;
}
