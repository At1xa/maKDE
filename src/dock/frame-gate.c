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
static pthread_mutex_t frame_lock = PTHREAD_MUTEX_INITIALIZER;
static id dock;
static int retired;
static unsigned long held;
static bool needs_frame;

static bool
update(id bar, SEL selector, double time, void *context)
{
	bool result;

	dispatch_group_enter(mak4_calls());
	pthread_mutex_lock(&frame_lock);
	/* The throttle predicate checks the native event queue. A transition
	 * that started in an earlier frame can also request another frame. */
	if (retired && bar == dock && !needs_frame &&
	    !MSG(bool, bar, "animationThreadShouldThrottle")) {
		held++;
		result = false;
	} else {
		result = ((bool (*)(id, SEL, double, void *))update_original)(bar,
		    selector, time, context);
		needs_frame = result;
	}
	pthread_mutex_unlock(&frame_lock);
	dispatch_group_leave(mak4_calls());
	return result;
}

static void
unhook(void)
{
	method_setImplementation(update_method, update_original);
	update_method = NULL;
	MSG(void, dock, "release");
	dock = nil;
}

int
dock_frames_retire(const char **error)
{
	Class bar;

	if (retired)
		return 0;
	bar = objc_getClass("DockBar");
	update_method = dock_method(bar, "animationThreadUpdateAtTime:withContext:",
	    "B32@0:8d16^{?=BI}24");
	if (!update_method ||
	    !dock_method(bar, "animationThread", "@16@0:8") ||
	    !dock_method(bar, "animationThreadShouldThrottle", "B16@0:8") ||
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
	if (dock_lifecycle_retire(dock, error))
		goto fail;
	if (!dock_lifecycle_retired()) {
		dock_lifecycle_restore();
		*error = "Dock window stayed ordered in";
		goto fail;
	}
	held = 0;
	needs_frame = true;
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
