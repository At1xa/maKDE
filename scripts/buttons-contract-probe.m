#import <AppKit/AppKit.h>
#include <dlfcn.h>
#include <mach-o/loader.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <stdio.h>

int
main(int argc, char **argv)
{
	@autoreleasepool {
		const char *classes[] = { "_NSThemeWidgetCell", "_NSThemeWidget" };
		const char *selectors[] = { "updateLayerWithFrame:inView:", "updateLayer" };
		unsigned i, j;

		if (argc != 2)
			return 2;
		[NSApplication sharedApplication];
		for (i = 0; i < 2; i++) {
			Method method;
			const void *address;
			Dl_info info;
			const struct mach_header_64 *header;
			const struct load_command *command;
			char path[1024];
			FILE *file;

			method = class_getInstanceMethod(objc_getClass(classes[i]),
			    sel_registerName(selectors[i]));
			if (!method)
				return 1;
			address = ptrauth_strip(method_getImplementation(method),
			    ptrauth_key_function_pointer);
			if (!dladdr(address, &info))
				return 1;
			printf("%s %s %s offset=%lx image=%s uuid=", classes[i],
			    selectors[i], method_getTypeEncoding(method),
			    (unsigned long)((const char *)address - (const char *)info.dli_fbase),
			    info.dli_fname);
			header = info.dli_fbase;
			command = (const void *)(header + 1);
			for (j = 0; j < header->ncmds; j++) {
				if (command->cmd == LC_UUID) {
					const struct uuid_command *uuid = (const void *)command;
					unsigned k;
					for (k = 0; k < 16; k++)
						printf("%02x", uuid->uuid[k]);
				}
				command = (const void *)((const char *)command + command->cmdsize);
			}
			puts("");
			snprintf(path, sizeof(path), "%s/%s.arm64.bin", argv[1], classes[i]);
			file = fopen(path, "wbx");
			if (!file)
				return 1;
			if (fwrite(address, 1, 4096, file) != 4096 || fclose(file))
				return 1;
		}
	}
	return 0;
}
