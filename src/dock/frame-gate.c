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

#define MID(o, s) MSG(id, (o), (s))
#define MV(o, s) MSG(void, (o), (s))
#define MV1(o, s, T, a) MSG1(void, (o), (s), T, (a))
#define EVQ(b, body)                                                   \
        MV1((b), "accessingLockedEventQueue:", void (^)(id), ^(id q) { \
          body;                                                        \
        })
#define LOAD(p) __atomic_load_n(&(p), __ATOMIC_ACQUIRE)
#define STORE(p, v) __atomic_store_n(&(p), (v), __ATOMIC_RELEASE)
#define F0(fn, e)              \
        unsigned long fn(void) \
        {                      \
                return (e);    \
        }

static Method upd_m, prod_m;
static IMP upd_orig, prod_orig;
static pthread_mutex_t flk = PTHREAD_MUTEX_INITIALIZER;
static id dck;
static int ret;
static unsigned long nheld, nsvc;

struct frame_ctx {
	unsigned char updated;
	uint32_t flags;
};

static int
events_empty(id b)
{
	__block int e = 1;

	EVQ(b, e = MSG(unsigned char, q, "isEmpty") != 0);
	return e;
}

static unsigned char
service(id b, SEL s, struct frame_ctx *c, unsigned char *sh, void *tx)
{
	struct frame_ctx loc = { 0, 0 }, *ctx = c ? c : &loc;
	unsigned char ag, r;

	dispatch_group_enter(mak4_calls());
	if (LOAD(ret) && b == dck) {
		MV1(b, "setNeedUpdate:", unsigned char, 0);
		*ctx = (struct frame_ctx){ 0, 6 };
		if (sh)
			*sh = 0;
		EVQ(b, MV1(q, "performWithContext:", struct frame_ctx *, ctx));
		MV(b, "garbageCollectTilesToDelete");
		if (mak4_minimize_service())
			ctx->updated = 1;
		EVQ(b, MV(q, "performPostUpdateBlocks"));
		ag = (unsigned char)(mak4_minimize_pending() ||
		                     !events_empty(b));
		if (ag)
			MV1(b, "setNeedUpdate:", unsigned char, 1);
		__atomic_add_fetch(&nsvc, 1, __ATOMIC_RELAXED);
		r = ag;
	} else {
		r = ((unsigned char (*)(id, SEL, void *, unsigned char *,
		                        void *))prod_orig)(b, s, c, sh, tx);
	}
	dispatch_group_leave(mak4_calls());
	return r;
}

static unsigned char
update(id b, SEL s, double t, void *c)
{
	unsigned char r = 0;

	dispatch_group_enter(mak4_calls());
	pthread_mutex_lock(&flk);
	if (LOAD(ret) && b == dck && !mak4_minimize_pending() &&
	    events_empty(b)) {
		nheld++;
		MV1(b, "setNeedUpdate:", unsigned char, 0);
	} else {
		r = ((unsigned char (*)(id, SEL, double, void *))upd_orig)(
			b, s, t, c);
	}
	pthread_mutex_unlock(&flk);
	dispatch_group_leave(mak4_calls());
	return r;
}

static void
unhook(void)
{
	if (prod_m) {
		method_setImplementation(prod_m, prod_orig);
		prod_m = NULL;
	}
	method_setImplementation(upd_m, upd_orig);
	upd_m = NULL;
	MV(dck, "release");
	dck = nil;
}

int
dock_frames_retire(const char **err)
{
	static const struct {
		unsigned c;
		const char *sel, *enc;
	} r[10] = { { 0, "animationThreadUpdateAtTime:withContext:",
	              "B32@0:8d16^{?=BI}24" },
	            { 0, "updateWithContext:showDockWindow:transaction:",
		      "B40@0:8^{?=BI}16^B24^{_SLSTransaction=}32" },
	            { 0, "animationThread", "@16@0:8" },
	            { 0, "accessingLockedEventQueue:", "v24@0:8@?16" },
	            { 0, "garbageCollectTilesToDelete", "v16@0:8" },
	            { 0, "setNeedUpdate:", "v20@0:8B16" },
	            { 1, "isEmpty", "B16@0:8" },
	            { 1, "performWithContext:", "v24@0:8^{?=BI}16" },
	            { 1, "performPostUpdateBlocks", "v16@0:8" },
	            { 2, "wakeup", "v16@0:8" } };
	Class cls[3] = { objc_getClass("DockBar"),
	                 objc_getClass("DockEventQueue"),
	                 objc_getClass("DockAnimationThread") };
	Method prod;
	unsigned i;

	if (ret)
		return 0;
	for (i = 0; i < 10; i++)
		if (!dock_method(cls[r[i].c], r[i].sel, r[i].enc))
			return (*err = "Dock animation methods unavailable"),
			       -1;
	upd_m = dock_method(cls[0], r[0].sel, r[0].enc);
	prod = dock_method(cls[0], r[1].sel, r[1].enc);
	if (!(dck = dock_bar_retain()))
		return (*err = "Cannot locate the live DockBar"), -1;
	if (mak4_minimize_start(dck, err)) {
		MV(dck, "release");
		dck = nil;
		return -1;
	}
	pthread_mutex_lock(&flk);
	upd_orig = method_getImplementation(upd_m);
	method_setImplementation(upd_m, (IMP)update);
	prod_m = prod;
	prod_orig = method_getImplementation(prod);
	method_setImplementation(prod, (IMP)service);
	if (dock_lifecycle_retire(dck, err))
		goto fail;
	if (!dock_lifecycle_retired()) {
		dock_lifecycle_restore();
		*err = "Dock window stayed ordered in";
		goto fail;
	}
	nheld = 0;
	__atomic_store_n(&nsvc, 0, __ATOMIC_RELAXED);
	STORE(ret, 1);
	pthread_mutex_unlock(&flk);
	return 0;
fail:
	unhook();
	pthread_mutex_unlock(&flk);
	mak4_minimize_stop();
	return -1;
}

void
dock_frames_restore(void)
{
	id th;

	if (!ret)
		return;
	pthread_mutex_lock(&flk);
	th = MID(MID(dck, "animationThread"), "retain");
	mak4_minimize_stop();
	dock_lifecycle_restore();
	STORE(ret, 0);
	MV1(dck, "setNeedUpdate:", unsigned char, 1);
	unhook();
	pthread_mutex_unlock(&flk);
	MV(th, "wakeup");
	MV(th, "release");
}

int
dock_frames_retired(void)
{
	return LOAD(ret) && dock_lifecycle_retired();
}

unsigned long
dock_frames_held(void)
{
	unsigned long c;

	pthread_mutex_lock(&flk);
	c = nheld;
	pthread_mutex_unlock(&flk);
	return c;
}

F0(dock_frames_serviced, __atomic_load_n(&nsvc, __ATOMIC_RELAXED))
F0(dock_frames_refused, 0)
F0(dock_frames_tiles, dock_lifecycle_tiles())
F0(dock_frames_regions, dock_lifecycle_regions())
F0(dock_frames_rectangles, dock_lifecycle_rectangles())
