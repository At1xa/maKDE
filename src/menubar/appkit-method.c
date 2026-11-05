#include <dlfcn.h>
#include <mach-o/loader.h>
#include <objc/runtime.h>
#include <stdint.h>
#include <string.h>

#include "appkit-method.h"

static int
matching(IMP implementation)
{
	const uint8_t uuid[] = {0x61, 0xf7, 0x10, 0xbe, 0x91, 0x32,
	    0x3c, 0xc2, 0x88, 0x3d, 0x06, 0x63, 0x65, 0xfb, 0xa1, 0xad};
	Dl_info image;
	const struct mach_header_64 *header;
	const struct load_command *command;
	const char *cursor, *end;
	uint32_t i;

	if (!implementation || !dladdr((void *)implementation, &image))
		return 0;
	header = image.dli_fbase;
	if (!header || header->magic != MH_MAGIC_64)
		return 0;
	cursor = (const char *)(header + 1);
	end = cursor + header->sizeofcmds;
	for (i = 0; i < header->ncmds && cursor + sizeof(*command) <= end;
	    i++) {
		command = (const struct load_command *)cursor;
		if (command->cmdsize < sizeof(*command) ||
		    command->cmdsize > (size_t)(end - cursor))
			return 0;
		if (command->cmd == LC_UUID &&
		    command->cmdsize >= sizeof(struct uuid_command))
			return !memcmp(
			    ((const struct uuid_command *)command)->uuid,
			    uuid, sizeof(uuid));
		cursor += command->cmdsize;
	}
	return 0;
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
