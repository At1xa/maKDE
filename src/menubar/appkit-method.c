#include <dlfcn.h>
#include <mach-o/getsect.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <stdint.h>
#include <string.h>

#include "appkit-method.h"
#include "../objc-hook.h"

static int
matching(IMP implementation)
{
	static const char appkit[] =
	    "/System/Library/Frameworks/AppKit.framework/Versions/C/AppKit";
	const struct mach_header_64 *header;
	unsigned long size;
	Dl_info image;
	uintptr_t address, start;

	address = (uintptr_t)ptrauth_strip(implementation,
	    ptrauth_key_function_pointer);
	if (!dladdr((void *)address, &image) ||
	    strcmp(image.dli_fname, appkit))
		return 0;
	header = image.dli_fbase;
	if (!header || header->magic != MH_MAGIC_64)
		return 0;
	start = (uintptr_t)getsectiondata(header, "__TEXT", "__text", &size);
	return start && address >= start && address - start < size;
}

Method
mak4_appkit_method(Class type, const char *name, const char *encoding,
    int meta)
{
	Method entry;

	if (!type)
		return NULL;
	if (meta)
		type = object_getClass((id)type);
	entry = mak4_method(type, name, encoding, 1);
	if (!entry || !matching(method_getImplementation(entry)))
		return NULL;
	return entry;
}
