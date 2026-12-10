/*
 * Read-only Objective-C runtime inspector:
 *   objc-inspect selectors [SUBSTRING...]
 *   objc-inspect address CLASS (+/-) SELECTOR ...
 *   objc-inspect symbols OUTPUT.tsv CLASS_SUBSTRING...
 */
#include <CoreFoundation/CoreFoundation.h>
#include <ctype.h>
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/objc.h"
#include "probe-helpers.h"

static int
contains_ci(const char *haystack, const char *needle)
{
	size_t nlen = strlen(needle);
	const char *p;

	if (!nlen)
		return 1;
	for (p = haystack; *p; p++) {
		size_t i = 0;

		while (i < nlen && p[i] &&
		       tolower((unsigned char)p[i]) ==
		               tolower((unsigned char)needle[i]))
			i++;
		if (i == nlen)
			return 1;
	}
	return 0;
}

static int
matches_all(const char *s, int argc, char **argv)
{
	int i;

	for (i = 0; i < argc; i++)
		if (!contains_ci(s, argv[i]))
			return 0;
	return 1;
}

static int
find_slide(const void *base, intptr_t *slide)
{
	uint32_t i, n = _dyld_image_count();

	for (i = 0; i < n; i++) {
		if ((const void *)_dyld_get_image_header(i) == base) {
			*slide = _dyld_get_image_vmaddr_slide(i);
			return 1;
		}
	}
	return 0;
}

static void
print_uuid(FILE *out, const unsigned char uuid[16])
{
	size_t i;

	for (i = 0; i < 16; i++)
		fprintf(out, "%02x", uuid[i]);
}

static int
cmd_selectors(int argc, char **argv)
{
	unsigned count = 0, i, j;
	Class *classes = objc_copyClassList(&count);

	for (i = 0; i < count; i++) {
		const char *name = class_getName(classes[i]);
		int meta;

		for (meta = 0; meta < 2; meta++) {
			unsigned n = 0;
			Method *methods = class_copyMethodList(
				meta ? object_getClass((id)classes[i]) :
				       classes[i],
				&n);

			for (j = 0; j < n; j++) {
				const char *sel = sel_getName(
					method_getName(methods[j]));
				char combined[512];
				int ok = matches_all(sel, argc, argv);

				if (!ok) {
					snprintf(combined, sizeof(combined),
					         "%s%s", name, sel);
					ok = matches_all(combined, argc, argv);
				}
				if (ok)
					printf("%c[%s %s] %s\n",
					       meta ? '+' : '-', name, sel,
					       method_getTypeEncoding(
						       methods[j]));
			}
			free(methods);
		}
	}
	free(classes);
	return 0;
}

static int
cmd_address(int argc, char **argv)
{
	int i;

	for (i = 0; i + 2 < argc; i += 3) {
		int symbol = !strcmp(argv[i], "C");
		Class c = objc_getClass(argv[i]);
		int meta = argv[i + 1][0] == '+';
		SEL s = sel_registerName(argv[i + 2]);
		Method m = c ? (meta ? class_getClassMethod(c, s) :
		                       class_getInstanceMethod(c, s)) :
		               NULL;
		void *addr = symbol ? dlsym(RTLD_DEFAULT, argv[i + 2]) :
		             m      ? (void *)method_getImplementation(m) :
		                      NULL;
		Dl_info info = { 0 };
		intptr_t slide = 0;
		unsigned char uuid[16];

		if (!addr) {
			printf("%s %s%s: missing\n", argv[i], argv[i + 1],
			       argv[i + 2]);
			continue;
		}
		addr = ptrauth_strip(addr, ptrauth_key_function_pointer);
		dladdr(addr, &info);
		find_slide(info.dli_fbase, &slide);
		printf("%s[%s %s] %lx offset=%lx %s %s", argv[i + 1], argv[i],
		       argv[i + 2], (unsigned long)((uintptr_t)addr - slide),
		       (unsigned long)((uintptr_t)addr -
		                       (uintptr_t)info.dli_fbase),
		       m ? method_getTypeEncoding(m) : "C-ABI-unvalidated",
		       info.dli_fname);
		if (probe_image_uuid(info.dli_fbase, uuid)) {
			fputs(" uuid=", stdout);
			print_uuid(stdout, uuid);
		}
		putchar('\n');
	}
	return 0;
}

static void
emit_appkit(FILE *out, Class type, int meta)
{
	unsigned count = 0, i;
	Method *methods = class_copyMethodList(
		meta ? object_getClass((id)type) : type, &count);

	for (i = 0; i < count; i++) {
		void *code = ptrauth_strip(
			(void *)method_getImplementation(methods[i]),
			ptrauth_key_function_pointer);
		Dl_info info = { 0 };
		intptr_t slide = 0;

		if (!dladdr(code, &info) || !info.dli_fname ||
		    !strstr(info.dli_fname, "/AppKit.framework/") ||
		    !find_slide(info.dli_fbase, &slide))
			continue;
		fprintf(out, "%llx\t%c[%s_%s]\t%s\n",
		        (unsigned long long)((uintptr_t)code - slide),
		        meta ? '+' : '-', class_getName(type),
		        sel_getName(method_getName(methods[i])),
		        method_getTypeEncoding(methods[i]));
	}
	free(methods);
}

static int
cmd_symbols(int argc, char **argv)
{
	FILE *out;
	uint32_t img, nimg = _dyld_image_count();
	unsigned count = 0, ci;
	Class *types;

	if (argc < 2)
		return 2;
	out = fopen(argv[0], "w");
	if (!out) {
		perror(argv[0]);
		return 1;
	}
	for (img = 0; img < nimg; img++) {
		unsigned char uuid[16];

		if (!strstr(_dyld_get_image_name(img), "/AppKit.framework/"))
			continue;
		if (probe_image_uuid(_dyld_get_image_header(img), uuid)) {
			fputs("# AppKit UUID ", out);
			print_uuid(out, uuid);
			fputc('\n', out);
		}
	}
	types = objc_copyClassList(&count);
	for (ci = 0; ci < count; ci++) {
		int a, selected = 0;

		for (a = 1; a < argc; a++)
			if (strstr(class_getName(types[ci]), argv[a]))
				selected = 1;
		if (selected) {
			emit_appkit(out, types[ci], 0);
			emit_appkit(out, types[ci], 1);
		}
	}
	free(types);
	fclose(out);
	puts("Runtime AppKit method labels saved without activating an app.");
	return 0;
}

static int
usage(void)
{
	fputs("usage: objc-inspect selectors [SUBSTRING...]\n"
	      "       objc-inspect address CLASS (+/-) SELECTOR ...\n"
	      "       objc-inspect symbols OUTPUT.tsv CLASS_SUBSTRING...\n",
	      stderr);
	return 2;
}

int
main(int argc, char **argv)
{
	void *pool;
	int rc;

	if (argc < 2)
		return usage();
	pool = objc_autoreleasePoolPush();
	MSG(id, CLS("NSApplication"), "sharedApplication");
	if (!strcmp(argv[1], "selectors"))
		rc = cmd_selectors(argc - 2, argv + 2);
	else if (!strcmp(argv[1], "address"))
		rc = cmd_address(argc - 2, argv + 2);
	else if (!strcmp(argv[1], "symbols"))
		rc = cmd_symbols(argc - 2, argv + 2);
	else
		rc = usage();
	objc_autoreleasePoolPop(pool);
	return rc;
}
