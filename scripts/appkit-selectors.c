/*
 * Read-only: lists AppKit/SkyLight-linked Objective-C classes and methods
 * whose names contain every given substring (case-insensitive). Calls nothing
 * found.
 */
#include <CoreFoundation/CoreFoundation.h>
#include <ctype.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/objc.h"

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
matches(const char *s, int argc, char **argv)
{
	int i;

	for (i = 1; i < argc; i++)
		if (!contains_ci(s, argv[i]))
			return 0;
	return 1;
}

int
main(int argc, char **argv)
{
	void *pool = objc_autoreleasePoolPush();
	unsigned count = 0, i, j;
	Class *classes;

	MSG(id, CLS("NSApplication"), "sharedApplication");
	classes = objc_copyClassList(&count);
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
				int ok = matches(sel, argc, argv);

				if (!ok) {
					snprintf(combined, sizeof(combined),
					         "%s%s", name, sel);
					ok = matches(combined, argc, argv);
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
	objc_autoreleasePoolPop(pool);
	return 0;
}
