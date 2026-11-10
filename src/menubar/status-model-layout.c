#include <dlfcn.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <pthread.h>
#include <string.h>

#include "status-model.h"
#include "status-model-layout.h"

static Method layout;
static IMP original;

static void
resize(id self, SEL selector)
{
	if (!mak4_status_model_context(self))
		((void (*)(id, SEL))original)(self, selector);
}

int
mak4_status_model_layout_hook(void)
{
	static const char symbol[] =
	    "-[NSWindow(NSConstraintBasedLayoutInternal) "
	    "_changeWindowFrameFromConstraintsIfNecessary]";
	Class window;
	const char *path;
	Dl_info image;
	Method method;
	IMP implementation;
	const void *code;

	if (!pthread_main_np())
		return 0;
	if (layout)
		return method_getImplementation(layout) == (IMP)resize;
	window = objc_getClass("NSWindow");
	if (!window || !(path = class_getImageName(window)))
		return 0;
	method = class_getInstanceMethod(window,
	    sel_registerName("_changeWindowFrameFromConstraintsIfNecessary"));
	if (!method || strcmp(method_getTypeEncoding(method), "v16@0:8"))
		return 0;
	implementation = method_getImplementation(method);
	code = ptrauth_strip((void *)implementation,
	    ptrauth_key_function_pointer);
	if (!dladdr(code, &image) || image.dli_saddr != code ||
	    strcmp(image.dli_fname, path) || !image.dli_sname ||
	    strcmp(image.dli_sname, symbol))
		return 0;
	layout = method;
	original = method_setImplementation(layout, (IMP)resize);
	return 1;
}

void
mak4_status_model_layout_unhook(void)
{
	if (layout && method_getImplementation(layout) == (IMP)resize) {
		method_setImplementation(layout, original);
		layout = NULL;
	}
}
