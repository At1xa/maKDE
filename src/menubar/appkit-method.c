#include <objc/runtime.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "appkit-method.h"
#include "image-uuid.h"

static int
matching(IMP implementation)
{
	const uint8_t uuid[] = {0x61, 0xf7, 0x10, 0xbe, 0x91, 0x32,
	    0x3c, 0xc2, 0x88, 0x3d, 0x06, 0x63, 0x65, 0xfb, 0xa1, 0xad};

	return mak4_symbol_uuid((void *)implementation, uuid);
}

Method
mak4_appkit_method(Class type, const char *name, const char *encoding,
    int meta)
{
	Method entry;

	if (!type)
		return NULL;
	entry = meta ? class_getClassMethod(type, sel_registerName(name)) :
	    class_getInstanceMethod(type, sel_registerName(name));
	return entry && !strcmp(method_getTypeEncoding(entry), encoding) &&
	    matching(method_getImplementation(entry)) ? entry : NULL;
}
