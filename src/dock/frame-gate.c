#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <pthread.h>
#include <stdint.h>
#include <string.h>

#include "../inject/calls.h"
#include "../objc-hook.h"
#include "../objc.h"
#include "dock-objc.h"
#include "frame-gate.h"
#include "lifecycle.h"
#include "minimize-target.h"

#define EVQ(b, body)                                                   \
        MV1((b), "accessingLockedEventQueue:", void (^)(id), ^(id q) { \
          body;                                                        \
        })
#define F0(fn, e)              \
        unsigned long fn(void) \
        {                      \
                return (e);    \
        }

static struct mak4_hook upd_h, prod_h;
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

	ENT;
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
		                        void *))prod_h.original)(b, s, c, sh,
		                                                 tx);
	}
	LV;
	return r;
}

static unsigned char
update(id b, SEL s, double t, void *c)
{
	unsigned char r = 0;

	ENT;
	LK(flk);
	if (LOAD(ret) && b == dck && !mak4_minimize_pending() &&
	    events_empty(b)) {
		nheld++;
		MV1(b, "setNeedUpdate:", unsigned char, 0);
	} else {
		r = ((unsigned char (*)(id, SEL, double,
		                        void *))upd_h.original)(b, s, t, c);
	}
	UL(flk);
	LV;
	return r;
}

static void
unhook(void)
{
	mak4_hook_remove(&prod_h);
	mak4_hook_remove(&upd_h);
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
	Method upd, prod;
	unsigned i;

	if (ret)
		return 0;
	for (i = 0; i < 10; i++)
		if (!mak4_method(cls[r[i].c], r[i].sel, r[i].enc, 0))
			F("Dock animation methods unavailable");
	upd = mak4_method(cls[0], r[0].sel, r[0].enc, 0);
	prod = mak4_method(cls[0], r[1].sel, r[1].enc, 0);
	if (!(dck = dock_bar_retain()))
		F("Cannot locate the live DockBar");
	if (mak4_minimize_start(dck, err)) {
		MV(dck, "release");
		dck = nil;
		return -1;
	}
	LK(flk);
	mak4_hook_install(&upd_h, upd, (IMP)update);
	mak4_hook_install(&prod_h, prod, (IMP)service);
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
	UL(flk);
	return 0;
fail:
	unhook();
	UL(flk);
	mak4_minimize_stop();
	return -1;
}

void
dock_frames_restore(void)
{
	id th;

	if (!ret)
		return;
	LK(flk);
	th = MID(MID(dck, "animationThread"), "retain");
	mak4_minimize_stop();
	dock_lifecycle_restore();
	STORE(ret, 0);
	MV1(dck, "setNeedUpdate:", unsigned char, 1);
	unhook();
	UL(flk);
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

	LK(flk);
	c = nheld;
	UL(flk);
	return c;
}

F0(dock_frames_serviced, __atomic_load_n(&nsvc, __ATOMIC_RELAXED))
F0(dock_frames_tiles, dock_lifecycle_tiles())
F0(dock_frames_regions, dock_lifecycle_regions())
F0(dock_frames_rectangles, dock_lifecycle_rectangles())
