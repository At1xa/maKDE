#include <CoreFoundation/CoreFoundation.h>

#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <stdint.h>
#include <stdio.h>

#include "../src/objc.h"

int
main(int argc, char **argv)
{
	const char *names[] = {
		"layout", "updateLayer", "removeSubviews", "hasSubviews",
		"buttonCell", "attachToButton:"
	};
	const struct mach_header_64 *header;
	const struct load_command *command;
	Method method;
	Dl_info info;
	void *pool, *code;
	intptr_t slide;
	FILE *file;
	char path[1024];
	unsigned i, j, k;
	int ok = 1;

	if (argc != 2)
		return 2;
	if (!dlopen("/System/Library/Frameworks/AppKit.framework/AppKit",
	    RTLD_NOW))
		return 1;
	pool = objc_autoreleasePoolPush();
	MSG(id, CLS("NSApplication"), "sharedApplication");
	for (i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
		method = class_getInstanceMethod(
		    objc_getClass("NSThemeWidgetAppearanceBasedVisualProvider"),
		    sel_registerName(names[i]));
		if (!method) {
			ok = 0;
			break;
		}
		code = ptrauth_strip(method_getImplementation(method),
		    ptrauth_key_function_pointer);
		if (!dladdr(code, &info)) {
			ok = 0;
			break;
		}
		slide = 0;
		for (j = 0; j < _dyld_image_count(); j++)
			if (_dyld_get_image_header(j) == info.dli_fbase)
				slide = _dyld_get_image_vmaddr_slide(j);
		printf("%s %s 0x%lx %s uuid=", names[i],
		    method_getTypeEncoding(method),
		    (unsigned long)((uintptr_t)code - slide), info.dli_fname);
		header = info.dli_fbase;
		command = (const void *)(header + 1);
		for (j = 0; j < header->ncmds; j++) {
			if (command->cmd == LC_UUID) {
				const struct uuid_command *uuid = (const void *)command;
				for (k = 0; k < 16; k++)
					printf("%02x", uuid->uuid[k]);
			}
			command = (const void *)((const char *)command + command->cmdsize);
		}
		putchar('\n');
		snprintf(path, sizeof(path), "%s/%s.bin", argv[1], names[i]);
		file = fopen(path, "wbx");
		if (!file) {
			ok = 0;
			break;
		}
		ok = fwrite(code, 1, 4096, file) == 4096;
		if (fclose(file))
			ok = 0;
		if (!ok)
			break;
	}
	objc_autoreleasePoolPop(pool);
	return !ok;
}
