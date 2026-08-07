#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#ifndef MAK4_DOCK_PROBE_OUTPUT
#error "Define MAK4_DOCK_PROBE_OUTPUT to a file under build/probe"
#endif

static int
admitted(void)
{
	const struct mach_header_64 *h;
	const struct load_command *lc;
	unsigned int i;
	static const unsigned char uuid[] = {
		0x48, 0x5b, 0x91, 0x45, 0x9f, 0xf0, 0x37, 0x38,
		0xb6, 0xfd, 0xdc, 0x9d, 0x9e, 0xb5, 0x0e, 0x6c
	};

	h = (const struct mach_header_64 *)_dyld_get_image_header(0);
	if (!h || h->magic != MH_MAGIC_64)
		return 0;
	lc = (const struct load_command *)(h + 1);
	for (i = 0; i < h->ncmds; i++) {
		if (lc->cmd == LC_UUID)
			return !memcmp(((const struct uuid_command *)lc)->uuid,
			    uuid, sizeof(uuid));
		lc = (const struct load_command *)((const char *)lc +
		    lc->cmdsize);
	}
	return 0;
}


static void
inspect(void *unused)
{
	Class *classes;
	Method *methods;
	Ivar *ivars;
	FILE *out;
	unsigned int n, j, count, i;
	intptr_t slide;
	const char *name;
	id windows[3];
	CFArrayRef list;
	CFDictionaryRef row;
	int pid, wid, layer;
	CFIndex k;

	(void)unused;
	if (!admitted())
		return;
	out = fopen(MAK4_DOCK_PROBE_OUTPUT, "w");
	if (!out)
		return;
	slide = _dyld_get_image_vmaddr_slide(0);
	windows[0] = *(id *)(0x1003ec258ULL + slide);
	windows[1] = *(id *)(0x1003ec260ULL + slide);
	windows[2] = *(id *)(0x1003ec308ULL + slide);
	for (j = 0; j < 3; j++)
		fprintf(out, "WINDOW %p %s\n", (void *)windows[j],
		    object_getClassName(windows[j]));
	list = CGWindowListCopyWindowInfo(kCGWindowListOptionAll, 0);
	for (k = 0; list && k < CFArrayGetCount(list); k++) {
		row = CFArrayGetValueAtIndex(list, k);
		CFNumberGetValue(CFDictionaryGetValue(row, kCGWindowOwnerPID),
		    kCFNumberIntType, &pid);
		if (pid != getpid())
			continue;
		CFNumberGetValue(CFDictionaryGetValue(row, kCGWindowNumber),
		    kCFNumberIntType, &wid);
		CFNumberGetValue(CFDictionaryGetValue(row, kCGWindowLayer),
		    kCFNumberIntType, &layer);
		fprintf(out, "CGWINDOW %d layer=%d\n", wid, layer);
	}
	if (list)
		CFRelease(list);
	classes = objc_copyClassList(&count);
	for (i = 0; i < count; i++) {
		name = class_getName(classes[i]);
		if (strcmp(name, "DOCKProcessTile") &&
		    strcmp(name, "DOCKFileTile") &&
		    strcmp(name, "ECStatusLabelManager") &&
		    strcmp(name, "DOCKInstallTransaction") &&
		    strcmp(name, "Tile") && !strstr(name, "DockWindow") &&
		    !strstr(name, "DockLayer") &&
		    classes[i] != object_getClass(windows[0]) &&
		    classes[i] != object_getClass(windows[2]) &&
		    classes[i] != class_getSuperclass(
		    object_getClass(windows[0])))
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
			fprintf(out, "  IVAR %s %lx %s\n",
			    ivar_getName(ivars[j]),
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
