#include <dlfcn.h>
#include <float.h>
#include <math.h>
#include <mach-o/loader.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "status-contract.h"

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
