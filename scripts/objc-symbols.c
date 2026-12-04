/* Read-only runtime labels for stripped AppKit methods; no desktop
 * activation. */
#include <CoreFoundation/CoreFoundation.h>
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/objc.h"

static void
emit(FILE *output, Class type, int meta)
{
	unsigned count = 0, i;
	Method *methods = class_copyMethodList(
		meta ? object_getClass((id)type) : type, &count);

	for (i = 0; i < count; ++i) {
		IMP implementation = method_getImplementation(methods[i]);
		void *code = ptrauth_strip((void *)implementation,
		                           ptrauth_key_function_pointer);
		Dl_info image = { 0 };
		intptr_t slide = 0;
		int found = 0;
		uint32_t idx;

		if (!dladdr(code, &image) || !image.dli_fname ||
		    !strstr(image.dli_fname, "/AppKit.framework/"))
			continue;
		for (idx = 0; idx < _dyld_image_count(); ++idx)
			if ((const void *)_dyld_get_image_header(idx) ==
			    image.dli_fbase) {
				slide = _dyld_get_image_vmaddr_slide(idx);
				found = 1;
				break;
			}
		if (!found)
			continue;
		fprintf(output, "%llx\t%c[%s_%s]\t%s\n",
		        (unsigned long long)((uintptr_t)code - slide),
		        meta ? '+' : '-', class_getName(type),
		        sel_getName(method_getName(methods[i])),
		        method_getTypeEncoding(methods[i]));
	}
	free(methods);
}

int
main(int argc, char **argv)
{
	void *pool = objc_autoreleasePoolPush();
	FILE *output;
	uint32_t image, i;
	unsigned count = 0, ci;
	Class *types;

	if (argc < 3) {
		fputs("usage: objc-symbols OUTPUT.tsv "
		      "CLASS_OR_SELECTOR_SUBSTRING...\n",
		      stderr);
		objc_autoreleasePoolPop(pool);
		return 2;
	}
	MSG(id, CLS("NSApplication"), "sharedApplication");
	output = fopen(argv[1], "w");
	if (!output) {
		perror(argv[1]);
		objc_autoreleasePoolPop(pool);
		return 1;
	}
	for (image = 0; image < _dyld_image_count(); ++image) {
		const struct mach_header_64 *header;
		const uint8_t *cursor;

		if (!strstr(_dyld_get_image_name(image), "/AppKit.framework/"))
			continue;
		header = (const struct mach_header_64 *)_dyld_get_image_header(
			image);
		cursor = (const uint8_t *)(header + 1);
		for (i = 0; i < header->ncmds; ++i) {
			const struct load_command *command =
				(const struct load_command *)cursor;

			if (command->cmd == LC_UUID) {
				const struct uuid_command *uc =
					(const struct uuid_command *)command;
				size_t b;

				fprintf(output, "# AppKit UUID ");
				for (b = 0; b < sizeof(uc->uuid); b++)
					fprintf(output, "%02x", uc->uuid[b]);
				fprintf(output, "\n");
			}
			cursor += command->cmdsize;
		}
	}
	types = objc_copyClassList(&count);
	for (ci = 0; ci < count; ++ci) {
		int selected = 0, argument;

		for (argument = 2; argument < argc; ++argument)
			if (strstr(class_getName(types[ci]), argv[argument]))
				selected = 1;
		if (selected) {
			emit(output, types[ci], 0);
			emit(output, types[ci], 1);
		}
	}
	free(types);
	fclose(output);
	puts("Runtime AppKit method labels saved without activating an app.");
	objc_autoreleasePoolPop(pool);
	return 0;
}
