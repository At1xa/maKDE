#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <pthread.h>
#include <stdint.h>

#include "../inject/calls.h"
#include "../objc.h"
#include "frame-gate.h"
#include "lifecycle.h"
#include "minimize-target.h"

static Method update_method, producer_method;
static IMP update_original, producer_original;
static pthread_mutex_t frame_lock = PTHREAD_MUTEX_INITIALIZER;
static id dock;
static int retired;
static unsigned long held, services;

struct frame_context {
	unsigned char updated;
	uint32_t flags;
};

static unsigned char
service(id bar, SEL selector, struct frame_context *context,
        unsigned char *show, void *transaction)
{
	unsigned char result;

	dispatch_group_enter(mak4_calls());
	result = ((unsigned char (*)(id, SEL, void *, unsigned char *,
	                             void *))producer_original)(
		bar, selector, context, show, transaction);
	if (retired && bar == dock) {
		if (show)
			*show = 0;
		if (mak4_minimize_service())
			context->updated = 1;
		__atomic_add_fetch(&services, 1, __ATOMIC_RELAXED);
		result = (unsigned char)(result || context->updated);
	}
	dispatch_group_leave(mak4_calls());
	return result;
}

static unsigned char
update(id bar, SEL selector, double time, void *context)
{
	unsigned char result;

	dispatch_group_enter(mak4_calls());
	pthread_mutex_lock(&frame_lock);
	result = ((unsigned char (*)(id, SEL, double, void *))update_original)(
		bar, selector, time, context);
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
	Class bar = objc_getClass("DockBar");
	Class queue = objc_getClass("DockEventQueue");
	Class thread = objc_getClass("DockAnimationThread");
	Method producer;

	if (retired)
		return 0;
	update_method =
		dock_method(bar, "animationThreadUpdateAtTime:withContext:",
		            "B32@0:8d16^{?=BI}24");
	producer = dock_method(bar,
	                       "updateWithContext:showDockWindow:transaction:",
	                       "B40@0:8^{?=BI}16^B24^{_SLSTransaction=}32");
	if (!update_method || !producer ||
	    !dock_method(bar, "animationThread", "@16@0:8") ||
	    !dock_method(bar, "accessingLockedEventQueue:", "v24@0:8@?16") ||
	    !dock_method(queue, "isEmpty", "B16@0:8") ||
	    !dock_method(queue, "performWithContext:", "v24@0:8^{?=BI}16") ||
	    !dock_method(bar, "setNeedUpdate:", "v20@0:8B16") ||
	    !dock_method(thread, "wakeup", "v16@0:8"))
		return (*error = "Dock animation methods unavailable"), -1;
	if (!(dock = dock_bar_retain()))
		return (*error = "Cannot locate the live DockBar"), -1;
	if (mak4_minimize_start(dock, error)) {
		MSG(void, dock, "release");
		dock = nil;
		return -1;
	}
	pthread_mutex_lock(&frame_lock);
	update_original = method_getImplementation(update_method);
	method_setImplementation(update_method, (IMP)update);
	producer_method = producer;
	producer_original = method_getImplementation(producer);
	method_setImplementation(producer, (IMP)service);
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
	mak4_minimize_stop();
	dock_lifecycle_restore();
	retired = 0;
	MSG1(void, dock, "setNeedUpdate:", unsigned char, 1);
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
	unsigned long c;

	pthread_mutex_lock(&frame_lock);
	c = held;
	pthread_mutex_unlock(&frame_lock);
	return c;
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
