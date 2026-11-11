#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <libproc.h>
#include <notify.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdint.h>
#include <stdlib.h>
#include <unistd.h>

#include "../inject/calls.h"
#include "../inject/unload.h"
#include "../objc.h"
#include "menubar-fade.h"
#include "overview-blur.h"
#include "overview-notice.h"

static int token = -1, retired, unloading;
static dispatch_source_t owner;
static pid_t dock;

static void
fade_changed(int active)
{
	dispatch_group_enter(mak4_calls());
	dispatch_async(dispatch_get_main_queue(), ^{
		if (!retired && mak4_overview_blur_hooked())
			mak4_overview_blur_set_active(active);
		dispatch_group_leave(mak4_calls());
	});
}

static const void *
registry_key(void)
{
	return sel_registerName("mak4OverviewWallpaperOwner");
}

static void
stop_owner(void)
{
	if (owner) {
		dispatch_source_cancel(owner);
		dispatch_release(owner);
		owner = NULL;
	}
	dock = 0;
}

static void
retire(void)
{
	retired = 1;
	if (token >= 0)
		notify_cancel(token);
	token = -1;
	stop_owner();
	mak4_menubar_fade_set_observer(NULL);
	mak4_menubar_fade_restore();
	mak4_overview_blur_remove();
	objc_setAssociatedObject(CLS("CAContext"), registry_key(), nil,
	    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	mak4_unload_later(retire, NULL, mak4_calls(), NULL, &unloading);
}

static int
watch_owner(pid_t pid)
{
	dispatch_source_t source;
	struct proc_bsdinfo info;

	if (owner && dock == pid)
		return 1;
	stop_owner();
	if (pid <= 0 || proc_pidinfo(pid, PROC_PIDTBSDINFO, 0, &info,
	    sizeof(info)) != sizeof(info))
		return 0;
	source = dispatch_source_create(DISPATCH_SOURCE_TYPE_PROC,
	    (uintptr_t)pid, DISPATCH_PROC_EXIT, dispatch_get_main_queue());
	if (!source)
		return 0;
	owner = source;
	dock = pid;
	dispatch_group_enter(mak4_calls());
	dispatch_source_set_cancel_handler(source, ^{
		dispatch_group_leave(mak4_calls());
	});
	dispatch_source_set_event_handler(source, ^{
		dispatch_group_enter(mak4_calls());
		if (!retired && owner == source) {
			mak4_overview_blur_remove();
			stop_owner();
		}
		dispatch_group_leave(mak4_calls());
	});
	dispatch_resume(source);
	return 1;
}

static void
receive(int current)
{
	uint64_t state;
	double r, g, b;

	if (retired || notify_get_state(current, &state) != NOTIFY_STATUS_OK)
		return;
	if (!(state & MAK4_OVERVIEW_ENABLED)) {
		mak4_overview_blur_remove();
		stop_owner();
		return;
	}
	if (!watch_owner((pid_t)(state >> 32))) {
		mak4_overview_blur_remove();
		return;
	}
	r = (double)((state >> 16) & 255) / 255.0;
	g = (double)((state >> 8) & 255) / 255.0;
	b = (double)(state & 255) / 255.0;
	if (mak4_overview_blur_install(r, g, b))
		mak4_overview_blur_set_active(
		    !!(state & MAK4_OVERVIEW_ACTIVE));
}

__attribute__((constructor)) static void
start(void)
{
	dispatch_async(dispatch_get_main_queue(), ^{
		char name[128];
		id previous;
		void (*release)(void);

		previous = objc_getAssociatedObject(CLS("CAContext"),
		    registry_key());
		if (previous) {
			release = MSG(void *, previous, "pointerValue");
			release();
		}
		mak4_overview_notice_name(name, sizeof(name));
		if (notify_register_dispatch(name, &token,
		    dispatch_get_main_queue(), ^(int current) {
			dispatch_group_enter(mak4_calls());
			receive(current);
			dispatch_group_leave(mak4_calls());
		}) != NOTIFY_STATUS_OK) {
			token = -1;
			return;
		}
		objc_setAssociatedObject(CLS("CAContext"), registry_key(),
		    MSG1(id, CLS("NSValue"), "valueWithPointer:",
		    void *, retire),
		    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
		mak4_menubar_fade_set_observer(fade_changed);
		mak4_menubar_fade_install_notify();
		receive(token);
	});
}
