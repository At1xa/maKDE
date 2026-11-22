#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/objc.h"
#include "../src/dock/frame-gate.h"

#define CHECK(e) do { if (!(e)) { \
        fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #e); exit(1); \
} } while (0)

struct context { bool updated; unsigned flags; };
static id bar, queue, thread;
static unsigned events, pending, native_frames, transactions, services, wakes;
static int retired, showing, need_update;

Method
dock_method(Class cls, const char *name, const char *encoding)
{
	Method method = class_getInstanceMethod(cls, sel_registerName(name));

	return method && !strcmp(method_getTypeEncoding(method), encoding) ?
	    method : NULL;
}

id dock_bar_retain(void) { return MSG(id, bar, "retain"); }
int dock_lifecycle_retire(id value, const char **error)
{ (void)error; CHECK(value == bar); retired = 1; return 0; }
void dock_lifecycle_restore(void) { retired = 0; }
int dock_lifecycle_retired(void) { return retired; }
unsigned long dock_lifecycle_tiles(void) { return 0; }
unsigned long dock_lifecycle_regions(void) { return 0; }
unsigned long dock_lifecycle_rectangles(void) { return 0; }
int mak4_minimize_start(const char **error) { (void)error; return 0; }
int mak4_minimize_stop(void) { pending = 0; return 0; }
unsigned mak4_minimize_pending(void) { return pending; }
unsigned mak4_minimize_service(void)
{
	if (!pending)
		return 0;
	pending--;
	services++;
	return 1;
}

static bool empty(id self, SEL cmd)
{ (void)self; (void)cmd; return !events; }
static void perform(id self, SEL cmd, struct context *context)
{
	(void)self;
	(void)cmd;
	if (events) {
		context->updated = true;
		events--;
	}
}
static void access_queue(id self, SEL cmd, void (^read)(id))
{ (void)self; (void)cmd; read(queue); }
static void set_need(id self, SEL cmd, bool value)
{ (void)self; (void)cmd; need_update = value; }
static id get_thread(id self, SEL cmd)
{ (void)self; (void)cmd; return thread; }
static void wake(id self, SEL cmd)
{ (void)self; (void)cmd; wakes++; }
static bool produce(id self, SEL cmd, void *context, bool *show, void *tx)
{
	(void)self; (void)cmd; (void)context; (void)tx;
	*show = true;
	native_frames++;
	return true;
}
static bool update(id self, SEL cmd, double now, struct context *context)
{
	bool show = true, result;

	(void)cmd;
	CHECK(now == 1);
	transactions++;
	result = MSG3(bool, self, "updateWithContext:showDockWindow:transaction:",
	    void *, context, bool *, &show, void *, NULL);
	showing = show;
	return result;
}

static void
add(Class cls, const char *name, IMP implementation, const char *encoding)
{
	CHECK(class_addMethod(cls, sel_registerName(name), implementation,
	    encoding));
}

int
main(void)
{
	Class cls;
	struct context context = {0};
	const char *error = NULL;
	void *pool = objc_autoreleasePoolPush();

	cls = objc_allocateClassPair(objc_getClass("NSObject"), "DockEventQueue", 0);
	CHECK(cls);
	add(cls, "isEmpty", (IMP)empty, "B16@0:8");
	add(cls, "performWithContext:", (IMP)perform, "v24@0:8^{?=BI}16");
	objc_registerClassPair(cls);
	queue = MSG(id, (id)cls, "new");
	cls = objc_allocateClassPair(objc_getClass("NSObject"), "DockAnimationThread", 0);
	CHECK(cls);
	add(cls, "wakeup", (IMP)wake, "v16@0:8");
	objc_registerClassPair(cls);
	thread = MSG(id, (id)cls, "new");
	cls = objc_allocateClassPair(objc_getClass("NSObject"), "DockBar", 0);
	CHECK(cls);
	add(cls, "animationThread", (IMP)get_thread, "@16@0:8");
	add(cls, "setNeedUpdate:", (IMP)set_need, "v20@0:8B16");
	add(cls, "accessingLockedEventQueue:", (IMP)access_queue,
	    "v24@0:8@?16");
	add(cls, "animationThreadUpdateAtTime:withContext:", (IMP)update,
	    "B32@0:8d16^{?=BI}24");
	add(cls, "updateWithContext:showDockWindow:transaction:", (IMP)produce,
	    "B40@0:8^{?=BI}16^B24^{_SLSTransaction=}32");
	objc_registerClassPair(cls);
	bar = MSG(id, (id)cls, "new");
	CHECK(!dock_frames_retire(&error));
	CHECK(!MSG2(bool, bar, "animationThreadUpdateAtTime:withContext:",
	    double, 1, void *, &context));
	CHECK(!native_frames && !transactions && dock_frames_held() == 1);
	events = 1;
	CHECK(MSG2(bool, bar, "animationThreadUpdateAtTime:withContext:",
	    double, 1, void *, &context));
	CHECK(!events && !native_frames && !showing && context.updated);
	CHECK(context.flags == 6 && transactions == 1 && !need_update);
	pending = 2;
	CHECK(MSG2(bool, bar, "animationThreadUpdateAtTime:withContext:",
	    double, 1, void *, &context));
	CHECK(pending == 1 && services == 1 && need_update);
	CHECK(MSG2(bool, bar, "animationThreadUpdateAtTime:withContext:",
	    double, 1, void *, &context));
	CHECK(!pending && services == 2 && !need_update && !native_frames);
	CHECK(!MSG2(bool, bar, "animationThreadUpdateAtTime:withContext:",
	    double, 1, void *, &context));
	CHECK(transactions == 3 && dock_frames_held() == 2);
	dock_frames_restore();
	CHECK(!retired && wakes == 1);
	CHECK(MSG2(bool, bar, "animationThreadUpdateAtTime:withContext:",
	    double, 1, void *, &context));
	CHECK(native_frames == 1 && showing);
	MSG(void, bar, "release");
	MSG(void, queue, "release");
	MSG(void, thread, "release");
	objc_autoreleasePoolPop(pool);
	puts("PASS: idle skips all production; events and active window "
	    "transitions run without native strip frames; restore is exact");
	return 0;
}
