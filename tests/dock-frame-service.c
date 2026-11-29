#include "helpers.h"
#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <objc/message.h>
#include <objc/runtime.h>

#include "../src/dock/frame-gate.h"
#include "../src/objc.h"

#define UN __attribute__((unused))
#define Z(fn)                  \
        unsigned long fn(void) \
        {                      \
                return 0;      \
        }

struct context {
	unsigned char updated;
	unsigned flags;
};
struct mspec {
	const char *n;
	IMP imp;
	const char *e;
};

static id bar, queue, thread;
static unsigned evs, pblks, gc, pend, nfrms, txs, svcs, wakes;
static int ret, showing, need_upd, started;
static unsigned char prod_res = 1;

Method
dock_method(Class c, const char *n, const char *e)
{
	Method m = class_getInstanceMethod(c, sel_registerName(n));

	return m && !strcmp(method_getTypeEncoding(m), e) ? m : NULL;
}
id
dock_bar_retain(void)
{
	return MSG(id, bar, "retain");
}
int
dock_lifecycle_retire(id v, const char **e UN)
{
	CHECK(v == bar);
	ret = 1;
	return 0;
}
void
dock_lifecycle_restore(void)
{
	ret = 0;
}
int
dock_lifecycle_retired(void)
{
	return ret;
}
Z(dock_lifecycle_tiles)
Z(dock_lifecycle_regions)
Z(dock_lifecycle_rectangles)
int
mak4_minimize_start(id v, const char **e UN)
{
	CHECK(v == bar);
	started = 1;
	return 0;
}
int
mak4_minimize_stop(void)
{
	pend = 0;
	started = 0;
	return 0;
}
unsigned
mak4_minimize_pending(void)
{
	return pend;
}
unsigned
mak4_minimize_service(void)
{
	if (!pend)
		return 0;
	pend--;
	svcs++;
	return 1;
}

static unsigned char
empty(id s UN, SEL c UN)
{
	return !evs;
}
static void
perform(id s UN, SEL c UN, struct context *ctx)
{
	if (evs) {
		ctx->updated = 1;
		evs--;
	}
}
static void
bump(id s UN, SEL sel)
{
	const char *n = sel_getName(sel);

	if (n[0] == 'p' && pblks)
		pblks--;
	else if (n[0] == 'g')
		gc++;
	else if (n[0] == 'w')
		wakes++;
}
static void
access_queue(id s UN, SEL c UN, void (^rd)(id))
{
	rd(queue);
}
static void
set_need(id s UN, SEL c UN, unsigned char v)
{
	need_upd = v;
}
static id
get_thread(id s UN, SEL c UN)
{
	return thread;
}
static unsigned char
produce(id s UN, SEL c UN, void *ctx UN, unsigned char *sh, void *tx UN)
{
	*sh = 1;
	nfrms++;
	return prod_res;
}
static unsigned char
update(id s, SEL c UN, double now, struct context *ctx)
{
	unsigned char sh = 1, r;

	CHECK(now == 1);
	txs++;
	r = MSG3(unsigned char, s,
	         "updateWithContext:showDockWindow:transaction:", void *, ctx,
	         unsigned char *, &sh, void *, NULL);
	showing = sh;
	return r;
}

static id
reg_cls(const char *n, const struct mspec *ms, size_t cnt)
{
	Class c = objc_allocateClassPair(objc_getClass("NSObject"), n, 0);
	size_t i;

	CHECK(c);
	for (i = 0; i < cnt; i++)
		CHECK(class_addMethod(c, sel_registerName(ms[i].n), ms[i].imp,
		                      ms[i].e));
	objc_registerClassPair(c);
	return MSG(id, (id)c, "new");
}

static unsigned char
tick(struct context *ctx)
{
	return MSG2(unsigned char, bar,
	            "animationThreadUpdateAtTime:withContext:", double, 1,
	            void *, ctx);
}

int
main(void)
{
	static const struct mspec
		qms[3] = { { "isEmpty", (IMP)empty, "B16@0:8" },
		           { "performWithContext:", (IMP)perform,
		             "v24@0:8^{?=BI}16" },
		           { "performPostUpdateBlocks", (IMP)bump,
		             "v16@0:8" } },
		tms[1] = { { "wakeup", (IMP)bump, "v16@0:8" } },
		bms[6] = { { "animationThread", (IMP)get_thread, "@16@0:8" },
		           { "setNeedUpdate:", (IMP)set_need, "v20@0:8B16" },
		           { "garbageCollectTilesToDelete", (IMP)bump,
		             "v16@0:8" },
		           { "accessingLockedEventQueue:", (IMP)access_queue,
		             "v24@0:8@?16" },
		           { "animationThreadUpdateAtTime:withContext:",
		             (IMP)update, "B32@0:8d16^{?=BI}24" },
		           { "updateWithContext:showDockWindow:transaction:",
		             (IMP)produce,
		             "B40@0:8^{?=BI}16^B24^{_SLSTransaction=}32" } };
	struct context ctx = { 0 };
	const char *err = NULL;
	void *pool = objc_autoreleasePoolPush();

	queue = reg_cls("DockEventQueue", qms, 3);
	thread = reg_cls("DockAnimationThread", tms, 1);
	bar = reg_cls("DockBar", bms, 6);

	CHECK(!dock_frames_retire(&err) && started && dock_frames_retired());
	need_upd = 1;
	prod_res = 1;
	CHECK(!tick(&ctx) && !tick(&ctx) && dock_frames_held() == 2 && !txs &&
	      !nfrms && !need_upd && !dock_frames_serviced());

	evs = pblks = showing = 1;
	CHECK(!tick(&ctx) && !evs && !pblks && gc == 1 && txs == 1 && !nfrms &&
	      !showing && !need_upd && ctx.flags == 6 && ctx.updated &&
	      dock_frames_serviced() == 1);

	pend = 2;
	ctx = (struct context){ 0 };
	CHECK(tick(&ctx) && pend == 1 && svcs == 1 && gc == 2 && ctx.updated &&
	      ctx.flags == 6 && !showing && need_upd && !nfrms &&
	      dock_frames_serviced() == 2);

	CHECK(!tick(&ctx) && !pend && svcs == 2 && gc == 3 && ctx.updated &&
	      !showing && !need_upd && !nfrms && dock_frames_serviced() == 3);
	CHECK(!tick(&ctx) && dock_frames_held() == 3 && txs == 3 && !nfrms &&
	      dock_frames_serviced() == 3);

	dock_frames_restore();
	CHECK(!ret && !started && wakes == 1 && need_upd && tick(&ctx) &&
	      nfrms == 1 && showing);

	MSG(void, bar, "release");
	MSG(void, queue, "release");
	MSG(void, thread, "release");
	objc_autoreleasePoolPop(pool);
	puts("PASS: Dock frame gate holds idle frames, services "
	     "events/minimize without native production and restores cleanly");
	return 0;
}
