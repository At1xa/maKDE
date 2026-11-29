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

typedef void (^queue_block)(id);

static int
events_empty(id bar)
{
	__block int empty = 1;
	queue_block block = ^(id queue) {
	  empty = MSG(unsigned char, queue, "isEmpty") != 0;
	};

	MSG1(void, bar, "accessingLockedEventQueue:", queue_block, block);
	return empty;
}

static void
run_events(id bar, struct frame_context *context)
{
	queue_block block = ^(id queue) {
	  MSG1(void, queue, "performWithContext:", struct frame_context *,
	       context);
	};

	MSG1(void, bar, "accessingLockedEventQueue:", queue_block, block);
}

static void
run_post_update(id bar)
{
	queue_block block = ^(id queue) {
	  MSG(void, queue, "performPostUpdateBlocks");
	};

	MSG1(void, bar, "accessingLockedEventQueue:", queue_block, block);
}

static unsigned char
service(id bar, SEL selector, struct frame_context *context,
        unsigned char *show, void *transaction)
{
	struct frame_context local = { 0, 0 };
	struct frame_context *ctx = context ? context : &local;
	unsigned char again;
	unsigned char result;

	dispatch_group_enter(mak4_calls());
	if (__atomic_load_n(&retired, __ATOMIC_ACQUIRE) && bar == dock) {
		MSG1(void, bar, "setNeedUpdate:", unsigned char, 0);
		ctx->updated = 0;
		ctx->flags = 6;
		if (show)
			*show = 0;
		run_events(bar, ctx);
		MSG(void, bar, "garbageCollectTilesToDelete");
		if (mak4_minimize_service())
			ctx->updated = 1;
		run_post_update(bar);
		again = (unsigned char)(mak4_minimize_pending() != 0 ||
		                        !events_empty(bar));
		if (again)
			MSG1(void, bar, "setNeedUpdate:", unsigned char, 1);
		__atomic_add_fetch(&services, 1, __ATOMIC_RELAXED);
		dispatch_group_leave(mak4_calls());
		return again;
	}
	result = ((unsigned char (*)(id, SEL, void *, unsigned char *,
	                             void *))producer_original)(
		bar, selector, context, show, transaction);
	dispatch_group_leave(mak4_calls());
	return result;
}

static unsigned char
update(id bar, SEL selector, double time, void *context)
{
	unsigned char result;

	dispatch_group_enter(mak4_calls());
	pthread_mutex_lock(&frame_lock);
	if (__atomic_load_n(&retired, __ATOMIC_ACQUIRE) && bar == dock &&
	    !mak4_minimize_pending() && events_empty(bar)) {
		held++;
		MSG1(void, bar, "setNeedUpdate:", unsigned char, 0);
		pthread_mutex_unlock(&frame_lock);
		dispatch_group_leave(mak4_calls());
		return 0;
	}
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
	    !dock_method(bar, "garbageCollectTilesToDelete", "v16@0:8") ||
	    !dock_method(queue, "isEmpty", "B16@0:8") ||
	    !dock_method(queue, "performWithContext:", "v24@0:8^{?=BI}16") ||
	    !dock_method(queue, "performPostUpdateBlocks", "v16@0:8") ||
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
	__atomic_store_n(&retired, 1, __ATOMIC_RELEASE);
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
	__atomic_store_n(&retired, 0, __ATOMIC_RELEASE);
	MSG1(void, dock, "setNeedUpdate:", unsigned char, 1);
	unhook();
	pthread_mutex_unlock(&frame_lock);
	MSG(void, thread, "wakeup");
	MSG(void, thread, "release");
}

int
dock_frames_retired(void)
{
	return __atomic_load_n(&retired, __ATOMIC_ACQUIRE) &&
	       dock_lifecycle_retired();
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
