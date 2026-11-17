#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdlib.h>

#include "../inject/calls.h"
#include "../inject/unload.h"
#include "../objc.h"
#include "../dock/menubar-fade.h"

static int retired, unloading;

static const void *
registry_key(void)
{
	return sel_registerName("mak4OverviewWallpaperOwner");
}

static void
retire(void)
{
	retired = 1;
	mak4_menubar_fade_set_observer(NULL);
	mak4_menubar_fade_restore();
	objc_setAssociatedObject(CLS("CAContext"), registry_key(), nil,
	    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	mak4_unload_later(retire, NULL, mak4_calls(), NULL, &unloading);
}

static void
activate(void)
{
	id previous;
	void (*release)(void);

	previous = objc_getAssociatedObject(CLS("CAContext"), registry_key());
	if (previous) {
		/* A preceding runtime owns cleanup of its legacy wallpaper layers. */
		release = MSG(void *, previous, "pointerValue");
		release();
	}
	retired = 0;
	objc_setAssociatedObject(CLS("CAContext"), registry_key(),
	    MSG1(id, CLS("NSValue"), "valueWithPointer:", void *, retire),
	    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	mak4_menubar_fade_install_notify();
}

__attribute__((constructor)) static void
start(void)
{
	dispatch_async(dispatch_get_main_queue(), ^{
		activate();
	});
}
