/*
 * Read-only: prints the unslid (shared-cache static) address of Objective-C
 * implementations so they can be matched with saved Ghidra projects. Calls
 * nothing.
 */
#include <CoreFoundation/CoreFoundation.h>
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../src/objc.h"

int
main(int argc, char **argv)
{
	void *pool = objc_autoreleasePoolPush();
	int i;

	MSG(id, CLS("NSApplication"), "sharedApplication");
	for (i = 1; i + 2 < argc + 1 && i + 2 <= argc; i += 3) {
		int symbol = !strcmp(argv[i], "C");
		Class c = objc_getClass(argv[i]);
		int meta = argv[i + 1][0] == '+';
		SEL s = sel_registerName(argv[i + 2]);
		Method m = c ? (meta ? class_getClassMethod(c, s) :
		                       class_getInstanceMethod(c, s)) :
		               NULL;
		void *address = symbol ? dlsym(RTLD_DEFAULT, argv[i + 2]) :
		                m      ? (void *)method_getImplementation(m) :
		                         NULL;
		IMP imp;
		Dl_info info = { 0 };
		intptr_t slide = 0;
		uint32_t k, n;
		const struct mach_header_64 *header;

		if (!address) {
			printf("%s %s%s: missing\n", argv[i], argv[i + 1],
			       argv[i + 2]);
			continue;
		}
		imp = (IMP)address;
		dladdr(address, &info);
		for (k = 0; k < _dyld_image_count(); k++)
			if (_dyld_get_image_header(k) == info.dli_fbase) {
				slide = _dyld_get_image_vmaddr_slide(k);
				break;
			}
		printf("%s[%s %s] %lx offset=%lx %s %s", argv[i + 1], argv[i],
		       argv[i + 2], (unsigned long)((uintptr_t)imp - slide),
		       (unsigned long)((uintptr_t)imp -
		                       (uintptr_t)info.dli_fbase),
		       m ? method_getTypeEncoding(m) : "C-ABI-unvalidated",
		       info.dli_fname);
		header = (const struct mach_header_64 *)info.dli_fbase;
		if (header && header->magic == MH_MAGIC_64) {
			const struct load_command *command =
				(const struct load_command *)(header + 1);

			for (n = 0; n < header->ncmds; ++n) {
				if (command->cmd == LC_UUID &&
				    command->cmdsize >=
				            sizeof(struct uuid_command)) {
					const struct uuid_command *uc =
						(const struct uuid_command *)
							command;
					size_t b;

					printf(" uuid=");
					for (b = 0; b < sizeof(uc->uuid); b++)
						printf("%02x", uc->uuid[b]);
					break;
				}
				command = (const struct load_command
				                   *)((const char *)command +
				                      command->cmdsize);
			}
		}
		printf("\n");
	}
	objc_autoreleasePoolPop(pool);
	return 0;
}
