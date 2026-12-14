#include <CoreFoundation/CoreFoundation.h>
#include <objc/message.h>
#include <string.h>
#include "../objc-hook.h"
#include "../objc.h"
#include "native-events.h"
struct Mak4NativeEventCounts mak4_ne_cnt;
static struct mak4_hook hk[6];
static struct Mak4NativeEventCalls cb;
static int act, canc;
typedef void (*FV0)(id, SEL);
static void
begin(id o, SEL s, long m)
{
	((void (*)(id, SEL, long))hk[3].original)(o, s, m);
	act &&cb.begin ? cb.begin(o) : (void)0;
}
static void
reset(int **f)
{
	**f = 0;
}
static void
cancel(id o, SEL s)
{
	int k = s == sel_registerName("cancelTracking") ? 5 : 4;
	if (act && cb.cancel && !canc) {
		int *sc __attribute__((cleanup(reset))) = &canc;
		if (*sc = 1, cb.cancel(o))
			return;
	}
	((FV0)hk[k].original)(o, s);
}
void
mak4_native_events_set_active(int on)
{
	act = on != 0;
}
void
mak4_native_events_cancel(ARG(NSMenu) m)
{
	hk[4].original ?
		((FV0)hk[4].original)(
			m,
			sel_registerName("cancelTrackingWithoutAnimation")) :
		MV(m, "cancelTrackingWithoutAnimation");
}
static BOOL
on_ev(id o, SEL s, id e)
{
	int k = s == sel_registerName("_keyDownEventHandler:")   ? 1 :
	        s == sel_registerName("_trackDownEventHandler:") ? 2 :
	                                                           0;
	int (*fn)(id, id);
	if (!act)
		return ((BOOL (*)(id, SEL, id))hk[k].original)(o, s, e);
	fn = k == 1 ? cb.key : k == 2 ? cb.down : cb.mouse;
	k < 2 ? (void)(k ? mak4_ne_cnt.key++ : mak4_ne_cnt.mouse++) : (void)0;
	return fn && fn(o, k == 1 ? e : MID(e, "originalOrSyntheticEvent")) ?
	               YES :
	               ((BOOL (*)(id, SEL, id))hk[k].original)(o, s, e);
}
int
mak4_native_events_remove(void)
{
	return act = 0, memset(&cb, 0, sizeof(cb)),
	       mak4_hook_table_remove(hk, 6);
}
int
mak4_native_events_install(const struct Mak4NativeEventCalls *c)
{
	static const char sl[] =
		"_trackMovedDraggedEventHandler:\0_keyDownEventHandler:\0"
		"_trackDownEventHandler:\0beginTrackingSession:\0"
		"cancelTrackingWithoutAnimation\0cancelTracking\0";
	static const char *const en[3] = { "B24@0:8@16", "v24@0:8q16",
	                                   "v16@0:8" };
	const IMP im[6] = { (IMP)on_ev, (IMP)on_ev,  (IMP)on_ev,
	                    (IMP)begin, (IMP)cancel, (IMP)cancel };
	Class c0 = objc_getClass("NSMenuTrackingSession"),
	      c1 = objc_getClass("NSMenu");
	const char *p = sl, *ei = "000122";
	Method m[6];
	int i, r;
	if (!c || !mak4_method(objc_getClass("_NSMenuTrackingEvent"),
	                       "originalOrSyntheticEvent", "@16@0:8", 1))
		return 0;
	for (i = 0; i < 6; i++, p += strlen(p) + 1)
		if ((r = i < 2 || (i == 2 && c->down) ||
		         (i == 3 && c->begin) || (i >= 4 && c->cancel)),
		    !(m[i] = r ? mak4_method(i < 4 ? c0 : c1, p,
		                             en[ei[i] - '0'], 1) :
		                 0) &&
		            r)
			return 0;
	for (i = 0; i < 6; i++)
		m[i] ? mak4_hook_install(&hk[i], m[i], im[i]) : (void)0;
	return cb = *c, act = 1;
}
