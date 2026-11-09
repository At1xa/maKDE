#include <CommonCrypto/CommonDigest.h>
#include <CoreFoundation/CoreFoundation.h>
#include <dlfcn.h>
#include <float.h>
#include <math.h>
#include <mach-o/loader.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <pthread.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "status-contract.h"

static int
iskind(id object, Class base)
{
	Class class;

	for (class = object_getClass(object); class;
	    class = class_getSuperclass(class))
		if (class == base)
			return 1;
	return 0;
}

static id
object(id value, const char *name)
{
	return ((id (*)(id, SEL))objc_msgSend)(value, sel_registerName(name));
}

static int
dispose(id item, id window)
{
	static const unsigned char expected[CC_SHA256_DIGEST_LENGTH] = {
		0x01, 0x35, 0x62, 0xd2, 0xe3, 0xc6, 0x1d, 0xb3,
		0xf5, 0x84, 0x13, 0xa0, 0x3c, 0x52, 0xf6, 0x0b,
		0x3d, 0x71, 0xbd, 0x50, 0x57, 0xfe, 0x93, 0xa7,
		0x8f, 0xb0, 0x0e, 0xd7, 0x4a, 0x19, 0x2b, 0x22
	};
	unsigned char hash[sizeof(expected)];
	Method method;
	SEL selector;
	const void *code;
	long number;

	if (!iskind(window, objc_getClass("NSStatusBarWindow")))
		return 0;
	selector = sel_registerName("statusItem");
	method = class_getInstanceMethod(object_getClass(window), selector);
	if (!method || strcmp(method_getTypeEncoding(method), "@16@0:8") ||
	    object(window, "statusItem") != item)
		return 0;
	if (((signed char (*)(id, SEL))objc_msgSend)(window,
	    sel_registerName("isVisible")))
		return 0;
	selector = sel_registerName("windowNumber");
	number = ((long (*)(id, SEL))objc_msgSend)(window, selector);
	if (number < 0)
		return 1;
	selector = sel_registerName("_termWindowIfOwner");
	method = class_getInstanceMethod(object_getClass(window), selector);
	if (!method || strcmp(method_getTypeEncoding(method), "v16@0:8"))
		return 0;
	code = ptrauth_strip((void *)method_getImplementation(method),
	    ptrauth_key_function_pointer);
	CC_SHA256(code, 0x10c, hash);
	if (memcmp(hash, expected, sizeof(hash)))
		return 0;
	((void (*)(id, SEL))objc_msgSend)(window, selector);
	return ((long (*)(id, SEL))objc_msgSend)(window,
	    sel_registerName("windowNumber")) == -1;
}

int
mak4_status_dispose_backings(void *value, void *retired_window)
{
	id item = value, window, application;
	Class base = objc_getClass("NSStatusItem");
	CFArrayRef windows;
	CFIndex i;
	Method method;
	Ivar field;
	const char *fields[] = {"_fWindow", "_cgsItem"};
	size_t j;
	int result = 1;

	if (!pthread_main_np() || !iskind(item, base) ||
	    !mak4_status_contract())
		return 0;
	field = class_getInstanceVariable(base, "_fView");
	if ((Class)object(item, "class") != base ||
	    !iskind(object_getIvar(item, field),
	    objc_getClass("NSStatusBarButton")))
		return -1;
	for (j = 0; j < sizeof(fields) / sizeof(*fields); j++) {
		field = class_getInstanceVariable(base, fields[j]);
		if (object_getIvar(item, field))
			return 0;
	}
	if (retired_window && !dispose(item, retired_window))
		result = 0;
	application = object((id)objc_getClass("NSApplication"),
	    "sharedApplication");
	windows = (CFArrayRef)object(application, "windows");
	for (i = 0; windows && i < CFArrayGetCount(windows); i++) {
		window = (id)CFArrayGetValueAtIndex(windows, i);
		if (window == retired_window ||
		    !iskind(window, objc_getClass("NSStatusBarWindow")))
			continue;
		method = class_getInstanceMethod(object_getClass(window),
		    sel_registerName("statusItem"));
		if (method &&
		    !strcmp(method_getTypeEncoding(method), "@16@0:8") &&
		    object(window, "statusItem") == item &&
		    !dispose(item, window))
			result = 0;
	}
	return result;
}

int
mak4_status_window_term(void *item, void *window)
{
	if (!pthread_main_np() || !mak4_status_contract())
		return 0;
	return dispose(item, window);
}

void *
mak4_status_native_items(void)
{
	static const uint32_t words[] = {0xf9400400, 0xd65f03c0};
	Class bar = objc_getClass("NSStatusBar");
	Method method;
	const void *code;
	id owner, items;

	if (!bar || !mak4_status_contract())
		return NULL;
	method = class_getInstanceMethod(bar, sel_registerName("_statusItems"));
	if (!method || strcmp(method_getTypeEncoding(method), "@16@0:8"))
		return NULL;
	code = ptrauth_strip((void *)method_getImplementation(method),
	    ptrauth_key_function_pointer);
	if (memcmp(code, words, sizeof(words)))
		return NULL;
	owner = object((id)bar, "systemStatusBar");
	items = object(owner, "_statusItems");
	return items ? object(items, "allObjects") : NULL;
}

int
mak4_status_contract(void)
{
	static const uint8_t uuid[16] = {0x61, 0xf7, 0x10, 0xbe, 0x91, 0x32,
	                                 0x3c, 0xc2, 0x88, 0x3d, 0x06, 0x63,
	                                 0x65, 0xfb, 0xa1, 0xad};
	static const struct {
		const char *name, *encoding;
		ptrdiff_t offset;
	} fields[] = {{"_fWindow", "@\"NSStatusBarWindow\"", 32},
	              {"_fView", "@\"NSView\"", 40},
	              {"_cgsItem", "@\"NSCGSStatusItem\"", 8}};
	const uint32_t words[] = {0xf9401000, 0xd65f03c0};
	const struct mach_header_64 *header;
	const struct load_command *command;
	const char *end;
	const void *code;
	Class class;
	Method method;
	Ivar field;
	Dl_info image;
	size_t i;
	int match = 0;

	class = objc_getClass("NSStatusItem");
	method = class_getInstanceMethod(class, sel_registerName("_window"));
	if (!method || strcmp(method_getTypeEncoding(method), "@16@0:8"))
		return 0;
	code = ptrauth_strip((void *)method_getImplementation(method),
	                     ptrauth_key_function_pointer);
	if (!dladdr(code, &image) || memcmp(code, words, sizeof(words)))
		return 0;
	header = image.dli_fbase;
	if (!header || header->magic != MH_MAGIC_64)
		return 0;
	command = (const struct load_command *)(header + 1);
	end = (const char *)command + header->sizeofcmds;
	for (i = 0; i < header->ncmds; ++i) {
		if ((const char *)(command + 1) > end ||
		    command->cmdsize < sizeof(*command) ||
		    command->cmdsize > (size_t)(end - (const char *)command))
			return 0;
		if (command->cmd == LC_UUID &&
		    command->cmdsize >= sizeof(struct uuid_command))
			match = !memcmp(
			    ((const struct uuid_command *)command)->uuid, uuid,
			    sizeof(uuid));
		command = (const struct load_command *)((const char *)command +
		                                        command->cmdsize);
	}
	if (!match)
		return 0;
	for (i = 0; i < sizeof(fields) / sizeof(fields[0]); ++i) {
		field = class_getInstanceVariable(class, fields[i].name);
		if (!field || ivar_getOffset(field) != fields[i].offset ||
		    strcmp(ivar_getTypeEncoding(field), fields[i].encoding))
			return 0;
	}
	return 1;
}

/*
 * -[NSStatusItem _preferredPosition] (AppKit 0x18457137c): the autosaved
 * distance from the bar's trailing edge, FLT_MAX without one, as
 * _wakeStatusItem registers it. HUGE_VAL without a position or contract.
 */
double
mak4_status_preferred_position(void *item)
{
	static int admitted = -1;
	SEL selector;
	Method method;
	float position;

	selector = sel_registerName("_preferredPosition");
	if (admitted < 0) {
		method = class_getInstanceMethod(objc_getClass("NSStatusItem"),
		    selector);
		admitted = method &&
		    !strcmp(method_getTypeEncoding(method), "f16@0:8") &&
		    mak4_status_contract();
	}
	if (!admitted || !item)
		return HUGE_VAL;
	position = ((float (*)(void *, SEL))objc_msgSend)(item, selector);
	return isfinite(position) && position < FLT_MAX ? position : HUGE_VAL;
}
