#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>

#include "../inject/calls.h"
#include "../objc.h"
#include "frame-gate.h"
#include "lifecycle.h"
#include "minimize-target.h"

static Method update_method;
static IMP update_original;
static Method producer_method;
static IMP producer_original;
static pthread_mutex_t frame_lock = PTHREAD_MUTEX_INITIALIZER;
static id dock;
static int retired;
static unsigned long held;
static unsigned long services;

struct frame_context {
	bool updated;
	uint32_t flags;
};

static bool
service(id bar, SEL selector, struct frame_context *context, bool *show,
    void *transaction)
{
	unsigned count;
	bool result;
	void (^perform)(id) = ^(id queue) {
		MSG1(void, queue, "performWithContext:", void *, context);
	};

	dispatch_group_enter(mak4_calls());
	if (!retired || bar != dock) {
		result = ((bool (*)(id, SEL, void *, bool *, void *))
		    producer_original)(bar, selector, context, show, transaction);
		dispatch_group_leave(mak4_calls());
		return result;
	}
	MSG1(void, bar, "setNeedUpdate:", bool, false);
	context->updated = false;
	context->flags = 6;
	if (show)
		*show = false;
	MSG1(void, bar, "accessingLockedEventQueue:", void (^)(id), perform);
	count = mak4_minimize_service();
	if (count)
		context->updated = true;
	MSG1(void, bar, "setNeedUpdate:", bool, mak4_minimize_pending() != 0);
	__atomic_add_fetch(&services, 1, __ATOMIC_RELAXED);
	dispatch_group_leave(mak4_calls());
	return context->updated;
}

static int
events_empty(id bar)
{
	__block int empty = 0;
	void (^read)(id) = ^(id queue) {
		empty = MSG(bool, queue, "isEmpty");
	};

	MSG1(void, bar, "accessingLockedEventQueue:", void (^)(id), read);
	return empty;
}

static bool
update(id bar, SEL selector, double time, void *context)
{
	bool result;

	dispatch_group_enter(mak4_calls());
	pthread_mutex_lock(&frame_lock);
	if (retired && bar == dock && !mak4_minimize_pending() &&
	    events_empty(bar)) {
		held++;
		result = false;
	} else {
		result = ((bool (*)(id, SEL, double, void *))update_original)(
		    bar, selector, time, context);
	}
	pthread_mutex_unlock(&frame_lock);
	dispatch_group_leave(mak4_calls());
	return result;
}

static void
unhook(void)
{
	if (producer_method) {
		method_setImplementation(producer_method, producer_original);
		producer_method = NULL;
	}
	method_setImplementation(update_method, update_original);
	update_method = NULL;
	MSG(void, dock, "release");
	dock = nil;
}

int
dock_frames_retire(const char **error)
{
	Class bar;
	Method producer;

	if (retired)
		return 0;
	bar = objc_getClass("DockBar");
	update_method = dock_method(bar, "animationThreadUpdateAtTime:withContext:",
	    "B32@0:8d16^{?=BI}24");
	producer = dock_method(bar,
	    "updateWithContext:showDockWindow:transaction:",
	    "B40@0:8^{?=BI}16^B24^{_SLSTransaction=}32");
	if (!update_method || !producer ||
	    !dock_method(bar, "animationThread", "@16@0:8") ||
	    !dock_method(bar, "accessingLockedEventQueue:", "v24@0:8@?16") ||
	    !dock_method(objc_getClass("DockEventQueue"), "isEmpty", "B16@0:8") ||
	    !dock_method(objc_getClass("DockEventQueue"),
	    "performWithContext:", "v24@0:8^{?=BI}16") ||
	    !dock_method(bar, "setNeedUpdate:", "v20@0:8B16") ||
	    !dock_method(objc_getClass("DockAnimationThread"), "wakeup", "v16@0:8")) {
		*error = "Dock animation methods unavailable";
		return -1;
	}

	dock = dock_bar_retain();
	if (!dock) {
		*error = "Cannot locate the live DockBar";
		return -1;
	}
	if (mak4_minimize_start(error)) {
		MSG(void, dock, "release");
		dock = nil;
		return -1;
	}
	pthread_mutex_lock(&frame_lock);
	update_original = method_getImplementation(update_method);
	method_setImplementation(update_method, (IMP)update);
	producer_method = producer;
	producer_original = method_setImplementation(producer, (IMP)service);
	if (dock_lifecycle_retire(dock, error))
		goto fail;
	if (!dock_lifecycle_retired()) {
		dock_lifecycle_restore();
		*error = "Dock window stayed ordered in";
		goto fail;
	}
	held = 0;
	__atomic_store_n(&services, 0, __ATOMIC_RELAXED);
	retired = 1;
	pthread_mutex_unlock(&frame_lock);
	return 0;

fail:
	unhook();
	pthread_mutex_unlock(&frame_lock);
	mak4_minimize_stop();
	return -1;
}

void
dock_frames_restore(void)
{
	id thread;

	if (!retired)
		return;
	pthread_mutex_lock(&frame_lock);
	thread = MSG(id, MSG(id, dock, "animationThread"), "retain");
	dock_lifecycle_restore();
	mak4_minimize_stop();
	retired = 0;
	unhook();
	pthread_mutex_unlock(&frame_lock);
	MSG(void, thread, "wakeup");
	MSG(void, thread, "release");
}

int
dock_frames_retired(void)
{
	return retired && dock_lifecycle_retired();
}

unsigned long
dock_frames_held(void)
{
	unsigned long count;

	pthread_mutex_lock(&frame_lock);
	count = held;
	pthread_mutex_unlock(&frame_lock);
	return count;
}

unsigned long
dock_frames_serviced(void)
{
	return __atomic_load_n(&services, __ATOMIC_RELAXED);
}

unsigned long
dock_frames_refused(void)
{
	return 0;
}

unsigned long
dock_frames_tiles(void)
{
	return dock_lifecycle_tiles();
}

unsigned long
dock_frames_regions(void)
{
	return dock_lifecycle_regions();
}

unsigned long
dock_frames_rectangles(void)
{
	return dock_lifecycle_rectangles();
}
