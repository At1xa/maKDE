#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int
main(int argc, char **argv)
{
	Class type;
	Method method;
	const void *code;
	const struct mach_header_64 *image;
	const struct load_command *command;
	Dl_info info;
	intptr_t slide = 0;
	unsigned int i, j;
	unsigned long count;
	char *end;
	FILE *out;

	if (argc != 6)
		return 2;
	count = strtoul(argv[4], &end, 0);
	if (!*argv[4] || *end || !count || count > 4096)
		return 2;
	type = objc_getClass(argv[1]);
	method = argv[2][0] == '+' ? class_getClassMethod(type,
	    sel_registerName(argv[3])) : class_getInstanceMethod(type,
	    sel_registerName(argv[3]));
	if (!method)
		return 1;
	code = ptrauth_strip(method_getImplementation(method),
	    ptrauth_key_function_pointer);
	if (!dladdr(code, &info))
		return 1;
	image = info.dli_fbase;
	for (i = 0; i < _dyld_image_count(); i++)
		if (_dyld_get_image_header(i) == (const void *)image)
			slide = _dyld_get_image_vmaddr_slide(i);
	printf("%s %s %s address=%lx encoding=%s image=%s UUID=", argv[1],
	    argv[2], argv[3], (unsigned long)((uintptr_t)code - slide),
	    method_getTypeEncoding(method), info.dli_fname);
	command = (const void *)(image + 1);
	for (i = 0; i < image->ncmds; i++) {
		if (command->cmd == LC_UUID)
			for (j = 0; j < 16; j++)
				printf("%02x", ((const struct uuid_command *)command)
				    ->uuid[j]);
		command = (const void *)((const char *)command + command->cmdsize);
	}
	putchar('\n');
	if (!(out = fopen(argv[5], "wb")))
		return 1;
	if (fwrite(code, 1, count, out) != count) {
		fclose(out);
		return 1;
	}
	return fclose(out) != 0;
}
