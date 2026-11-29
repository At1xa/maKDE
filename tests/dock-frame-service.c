#include "helpers.h"
#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <objc/message.h>
#include <objc/runtime.h>

#include "../src/objc.h"
#include "../src/dock/frame-gate.h"

struct context {
	unsigned char updated;
	unsigned flags;
};

static id bar, queue, thread;
static unsigned events, post_blocks, gc, pending, native_frames, transactions;
static unsigned services, wakes;
static int retired, showing, need_update, started;
static unsigned char produce_result = 1;

Method
dock_method(Class cls, const char *name, const char *encoding)
{
	Method method = class_getInstanceMethod(cls, sel_registerName(name));

	return method && !strcmp(method_getTypeEncoding(method), encoding) ?
	               method :
	               NULL;
}

id
dock_bar_retain(void)
{
	return MSG(id, bar, "retain");
}

int
dock_lifecycle_retire(id value, const char **error)
{
	(void)error;
	CHECK(value == bar);
	retired = 1;
	return 0;
}

void
dock_lifecycle_restore(void)
{
	retired = 0;
}
int
dock_lifecycle_retired(void)
{
	return retired;
}
unsigned long
dock_lifecycle_tiles(void)
{
	return 0;
}
unsigned long
dock_lifecycle_regions(void)
{
	return 0;
}
unsigned long
dock_lifecycle_rectangles(void)
{
	return 0;
}

int
mak4_minimize_start(id value, const char **error)
{
	(void)error;
	CHECK(value == bar);
	started = 1;
	return 0;
}

int
mak4_minimize_stop(void)
{
	pending = 0;
	started = 0;
	return 0;
}
unsigned
mak4_minimize_pending(void)
{
	return pending;
}

unsigned
mak4_minimize_service(void)
{
	if (!pending)
		return 0;
	pending--;
	services++;
	return 1;
}

static unsigned char
empty(id self, SEL c)
{
	(void)self;
	(void)c;
	return !events;
}

static void
perform(id self, SEL cmd, struct context *context)
{
	(void)self;
	(void)cmd;
	if (events) {
		context->updated = 1;
		events--;
	}
}

static void
post_update(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	if (post_blocks)
		post_blocks--;
}

static void
collect_tiles(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	gc++;
}

static void
access_queue(id self, SEL cmd, void (^read)(id))
{
	(void)self;
	(void)cmd;
	read(queue);
}

static void
set_need(id self, SEL cmd, unsigned char value)
{
	(void)self;
	(void)cmd;
	need_update = value;
}

static id
get_thread(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	return thread;
}
static void
wake(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	wakes++;
}

static unsigned char
produce(id self, SEL cmd, void *context, unsigned char *show, void *tx)
{
	(void)self;
	(void)cmd;
	(void)context;
	(void)tx;
	*show = 1;
	native_frames++;
	return produce_result;
}

static unsigned char
update(id self, SEL cmd, double now, struct context *context)
{
	unsigned char show = 1, result;

	(void)cmd;
	CHECK(now == 1);
	transactions++;
	result = MSG3(unsigned char, self,
	              "updateWithContext:showDockWindow:transaction:", void *,
	              context, unsigned char *, &show, void *, NULL);
	showing = show;
	return result;
}

static void
add(Class cls, const char *name, IMP impl, const char *enc)
{
	CHECK(class_addMethod(cls, sel_registerName(name), impl, enc));
}

int
main(void)
{
	Class cls;
	struct context context = { 0 };
	const char *error = NULL;
	void *pool = objc_autoreleasePoolPush();

	cls = objc_allocateClassPair(objc_getClass("NSObject"),
	                             "DockEventQueue", 0);
	CHECK(cls);
	add(cls, "isEmpty", (IMP)empty, "B16@0:8");
	add(cls, "performWithContext:", (IMP)perform, "v24@0:8^{?=BI}16");
	add(cls, "performPostUpdateBlocks", (IMP)post_update, "v16@0:8");
	objc_registerClassPair(cls);
	queue = MSG(id, (id)cls, "new");

	cls = objc_allocateClassPair(objc_getClass("NSObject"),
	                             "DockAnimationThread", 0);
	CHECK(cls);
	add(cls, "wakeup", (IMP)wake, "v16@0:8");
	objc_registerClassPair(cls);
	thread = MSG(id, (id)cls, "new");

	cls = objc_allocateClassPair(objc_getClass("NSObject"), "DockBar", 0);
	CHECK(cls);
	add(cls, "animationThread", (IMP)get_thread, "@16@0:8");
	add(cls, "setNeedUpdate:", (IMP)set_need, "v20@0:8B16");
	add(cls, "garbageCollectTilesToDelete", (IMP)collect_tiles, "v16@0:8");
	add(cls, "accessingLockedEventQueue:", (IMP)access_queue,
	    "v24@0:8@?16");
	add(cls, "animationThreadUpdateAtTime:withContext:", (IMP)update,
	    "B32@0:8d16^{?=BI}24");
	add(cls, "updateWithContext:showDockWindow:transaction:", (IMP)produce,
	    "B40@0:8^{?=BI}16^B24^{_SLSTransaction=}32");
	objc_registerClassPair(cls);
	bar = MSG(id, (id)cls, "new");

	CHECK(!dock_frames_retire(&error) && started && dock_frames_retired());

	/* Idle updates are held before creating transactions or native frames
	 */
	need_update = 1;
	produce_result = 1;
	CHECK(!MSG2(unsigned char, bar,
	            "animationThreadUpdateAtTime:withContext:", double, 1,
	            void *, &context));
	CHECK(!MSG2(unsigned char, bar,
	            "animationThreadUpdateAtTime:withContext:", double, 1,
	            void *, &context));
	CHECK(dock_frames_held() == 2 && !transactions && !native_frames &&
	      !need_update && !dock_frames_serviced());

	/* Queued events service cleanly without invoking native production */
	events = 1;
	post_blocks = 1;
	showing = 1;
	CHECK(!MSG2(unsigned char, bar,
	            "animationThreadUpdateAtTime:withContext:", double, 1,
	            void *, &context));
	CHECK(!events && !post_blocks && gc == 1 && transactions == 1 &&
	      !native_frames && !showing && !need_update &&
	      context.flags == 6 && context.updated &&
	      dock_frames_serviced() == 1);

	/* Active minimize service sets updated=1 and forces true while pending
	 */
	pending = 2;
	context.updated = 0;
	context.flags = 0;
	CHECK(MSG2(unsigned char, bar,
	           "animationThreadUpdateAtTime:withContext:", double, 1,
	           void *, &context));
	CHECK(pending == 1 && services == 1 && gc == 2 && context.updated &&
	      context.flags == 6 && !showing && need_update &&
	      !native_frames && dock_frames_serviced() == 2);

	CHECK(!MSG2(unsigned char, bar,
	            "animationThreadUpdateAtTime:withContext:", double, 1,
	            void *, &context));
	CHECK(!pending && services == 2 && gc == 3 && context.updated &&
	      !showing && !need_update && !native_frames &&
	      dock_frames_serviced() == 3);

	/* Subsequent idle tick is held again */
	CHECK(!MSG2(unsigned char, bar,
	            "animationThreadUpdateAtTime:withContext:", double, 1,
	            void *, &context));
	CHECK(dock_frames_held() == 3 && transactions == 3 && !native_frames &&
	      dock_frames_serviced() == 3);

	dock_frames_restore();
	CHECK(!retired && !started && wakes == 1 && need_update);
	CHECK(MSG2(unsigned char, bar,
	           "animationThreadUpdateAtTime:withContext:", double, 1,
	           void *, &context) &&
	      native_frames == 1 && showing);

	MSG(void, bar, "release");
	MSG(void, queue, "release");
	MSG(void, thread, "release");
	objc_autoreleasePoolPop(pool);
	puts("PASS: Dock frame gate holds idle frames, services events/"
	     "minimize without native production and restores cleanly");
	return 0;
}
