#include <dispatch/dispatch.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dock-theme-build.h"

#ifndef MAK4_DOCK_PROBE_OUTPUT
#error "Define MAK4_DOCK_PROBE_OUTPUT under build/probe"
#endif

static void
inspect(void *unused)
{
	Class *classes;
	Method *methods;
	Ivar *ivars;
	FILE *out;
	const char *name;
	unsigned int i, j, count, n;
	intptr_t slide;

	(void)unused;
	if (!dock_theme_build() ||
	    !(out = fopen(MAK4_DOCK_PROBE_OUTPUT, "w")))
		return;
	fputs("Dock C53975B1-2956-3ED4-B699-D4CE2E6A602C\n", out);
	slide = _dyld_get_image_vmaddr_slide(0);
	classes = objc_copyClassList(&count);
	for (i = 0; i < count; i++) {
		name = class_getName(classes[i]);
		if (!strstr(name, "Floor") && !strstr(name, "Material") &&
		    !strstr(name, "Tile") && !strstr(name, "DockLayer") &&
		    strcmp(name, "SavedImageInfo") &&
		    strcmp(name, "DOCKInstallTransaction") &&
		    strcmp(name, "DOCKFileTile"))
			continue;
		fprintf(out, "CLASS %s\n", name);
		methods = class_copyMethodList(classes[i], &n);
		for (j = 0; j < n; j++)
			fprintf(out, "  %lx %s %s\n", (unsigned long)
			    ptrauth_strip(method_getImplementation(methods[j]),
			    ptrauth_key_asia) - slide,
			    sel_getName(method_getName(methods[j])),
			    method_getTypeEncoding(methods[j]));
		free(methods);
		ivars = class_copyIvarList(classes[i], &n);
		for (j = 0; j < n; j++)
			fprintf(out, "  IVAR %s %lx %s\n", ivar_getName(ivars[j]),
			    (unsigned long)ivar_getOffset(ivars[j]),
			    ivar_getTypeEncoding(ivars[j]));
		free(ivars);
	}
	free(classes);
	fclose(out);
}

__attribute__((constructor)) static void
start(void)
{
	dispatch_async_f(dispatch_get_main_queue(), NULL, inspect);
}
