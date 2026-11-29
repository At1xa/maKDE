#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int
admitted(void)
{
	const struct mach_header_64 *h;
	const struct load_command *lc;
	unsigned int i;
	static const unsigned char uuid[] = { 0xc5, 0x39, 0x75, 0xb1,
	                                      0x29, 0x56, 0x3e, 0xd4,
	                                      0xb6, 0x99, 0xd4, 0xce,
	                                      0x2e, 0x6a, 0x60, 0x2c };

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

static id
bar_obj(id bar, const char *sel)
{
	return bar ? ((id (*)(id, SEL))objc_msgSend)(bar,
	                                             sel_registerName(sel)) :
	             nil;
}

static void
inspect(void *unused)
{
	Class *classes, w0_cls, w2_cls;
	Method *methods;
	Ivar *ivars;
	FILE *out;
	unsigned int n, j, count, i;
	intptr_t slide;
	const char *name;
	id bar, windows[3];
	CFArrayRef list;
	CFDictionaryRef row;
	int pid, wid, layer;
	CFIndex k;
	void (*unfair_lock)(void *) =
		dlsym(RTLD_DEFAULT, "os_unfair_lock_lock");
	void (*unfair_unlock)(void *) =
		dlsym(RTLD_DEFAULT, "os_unfair_lock_unlock");
	void *lock;

	(void)unused;
	if (!admitted() || !unfair_lock || !unfair_unlock)
		return;
	out = fopen(MAK4_DOCK_PROBE_OUTPUT, "w");
	if (!out)
		return;
	slide = _dyld_get_image_vmaddr_slide(0);
	lock = (void *)(0x100329c18ULL + slide);
	unfair_lock(lock);
	bar = *(id *)(0x100329ba8ULL + slide);
	windows[0] = bar_obj(bar, "window");
	windows[1] = bar_obj(bar, "windowCopy");
	windows[2] = bar_obj(bar, "tileDragWindow");
	unfair_unlock(lock);
	for (j = 0; j < 3; j++)
		fprintf(out, "WINDOW %p %s\n", (void *)windows[j],
		        windows[j] ? object_getClassName(windows[j]) : "nil");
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
	w0_cls = windows[0] ? object_getClass(windows[0]) : Nil;
	w2_cls = windows[2] ? object_getClass(windows[2]) : Nil;
	classes = objc_copyClassList(&count);
	for (i = 0; i < count; i++) {
		name = class_getName(classes[i]);
		if (strcmp(name, "DockBar") &&
		    strcmp(name, "DOCKProcessTile") &&
		    strcmp(name, "DOCKFileTile") &&
		    strcmp(name, "ECStatusLabelManager") &&
		    strcmp(name, "DOCKInstallTransaction") &&
		    strcmp(name, "Tile") && strcmp(name, "DockWindowCopy") &&
		    strcmp(name, "TileDragWindow") &&
		    !strstr(name, "DockWindow") &&
		    !strstr(name, "DockLayer") &&
		    (!w0_cls || (classes[i] != w0_cls &&
		                 classes[i] != class_getSuperclass(w0_cls))) &&
		    (!w2_cls || classes[i] != w2_cls))
			continue;
		fprintf(out, "CLASS %s\n", name);
		methods = class_copyMethodList(classes[i], &n);
		for (j = 0; j < n; j++)
			fprintf(out, "  %lx %s %s\n",
			        (unsigned long)ptrauth_strip(
					method_getImplementation(methods[j]),
					ptrauth_key_asia) -
			                slide,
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
