#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dlfcn.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "../objc.h"
#include "native-events.h"
#include "popup-anchor.h"
#include "popup-hold.h"
#include "popup-session.h"

typedef id (*mak4_other_ev_fn)(id, SEL, size_t, CGPoint, size_t, double, long,
                               id, short, long, long);
typedef void *(*mak4_get_q_fn)(void);
typedef unsigned char (*mak4_in_q_fn)(void *, const void *);
typedef int32_t (*mak4_rem_ev_fn)(void *, const void *);
struct guard {
	struct mak4_popup_session *s;
	int flag, ok;
};
extern id NSApp;
static struct mak4_popup_session *active_stack[8];
static size_t active_depth;
static int ne_installed;
static void (*default_repost)(CGPoint, unsigned long, unsigned long, double,
                              void *);
static void *default_repost_ctx;

static void
reset_int(int **p)
{
	**p = 0;
}
static int
session_remove_ne(void)
{
	return !ne_installed ||
	       (mak4_native_events_remove() ? (ne_installed = 0, 1) : 0);
}
static void
session_clear_repost(struct mak4_popup_session *s)
{
	if (!s)
		return;
	mak4_assign(&s->repost_ev, 0);
	s->repost_pt = CGPointZero;
	s->repost_btn = s->repost_mods = 0;
	s->repost_at = s->repost_ts = 0.0;
	s->has_repost = 0;
}
static id
tracker_menu(id tr)
{
	Ivar rt;
	id im;
	if (!tr)
		return 0;
	if ((rt = class_getInstanceVariable(object_getClass(tr),
	                                    "_rootMenu")) &&
	    ivar_getTypeEncoding(rt)[0] == '@' &&
	    (im = object_getIvar(tr, rt)))
		return im;
	return mak4_responds(tr, "_firstContextualImpl") &&
	                       mak4_responds(
				       (im = MID(tr, "_firstContextualImpl")),
				       "menu") ?
	               MID(im, "menu") :
	               0;
}
static id
session_menu(const struct mak4_popup_session *s)
{
	id m;
	if (!s || !s->active)
		return 0;
	m = s->ops && s->ops->active_menu ?
	            s->ops->active_menu(s->cur.bytes, s->ctx) :
	            0;
	return m ? m : (id)s->auto_menu;
}
static int
session_owns_menu(const struct mak4_popup_session *s, id m)
{
	id cur_m;
	if (!s || !s->active || !m)
		return 0;
	if ((cur_m = session_menu(s)) &&
	    (m == cur_m || (mak4_responds(cur_m, "_nextMenu") &&
	                    MID(cur_m, "_nextMenu") == m)))
		return 1;
	return s->ops && s->ops->owns_menu && s->ops->owns_menu(m, s->ctx);
}
static int
session_owns_tracker(const struct mak4_popup_session *s, id tr)
{
	if (!s || !s->active || !tr)
		return 0;
	if (s->tracker && tr == (id)s->tracker)
		return 1;
	return session_menu(s) ?
	               session_owns_menu(s, tracker_menu(tr)) :
	               !(s->ops && s->ops->active_menu) && !s->tracker;
}
static void
session_wake(struct mak4_popup_session *s)
{
	static const char es[] =
		"otherEventWithType:location:modifierFlags:timestamp:"
		"windowNumber:context:subtype:data1:data2:";
	id ev;
	if (!s || s->woken || !NSApp)
		return;
	if ((ev = ((mak4_other_ev_fn)objc_msgSend)(
		     CLS("NSEvent"), sel_registerName(es), (size_t)15,
		     CGPointZero, (size_t)0, 0.0, 0L, (id)0, (short)0x4d35,
		     (long)(uintptr_t)s, 0L))) {
		mak4_assign(&s->wake_ev, ev);
		s->woken = 1;
		MV2(NSApp, "postEvent:atStart:", id, ev, BOOL, NO);
	}
}
static void
session_clear_wake(struct mak4_popup_session *s)
{
	mak4_get_q_fn gq;
	mak4_in_q_fn iq;
	mak4_rem_ev_fn rq;
	id ev;
	const void *er;
	void *q;
	if (!s)
		return;
	ev = (id)s->wake_ev;
	s->woken = 0;
	if (!ev)
		return;
	gq = (mak4_get_q_fn)dlsym(RTLD_DEFAULT, "GetMainEventQueue");
	iq = (mak4_in_q_fn)dlsym(RTLD_DEFAULT, "IsEventInQueue");
	rq = (mak4_rem_ev_fn)dlsym(RTLD_DEFAULT, "RemoveEventFromQueue");
	if (gq && rq && (q = gq()) &&
	    (er = MSG(const void *, ev, "eventRef")) && (!iq || iq(q, er)))
		rq(q, er);
	mak4_assign(&s->wake_ev, 0);
}
static void
session_cancel_current(struct mak4_popup_session *s, int instant,
                       int clear_pend)
{
	id m;
	if (!s)
		return;
	if (clear_pend)
		s->has_pend = 0;
	if (!s->active || !(m = session_menu(s)))
		return;
	if (instant)
		mak4_native_events_cancel(m);
	else {
		int *cf __attribute__((cleanup(reset_int))) = &s->cancelling;
		*cf = 1;
		MV(m, "cancelTracking");
	}
	session_wake(s);
}
static void
session_request_switch(struct mak4_popup_session *s, const void *next)
{
	Class pop_cls;
	if (!s || !s->active || !next || !s->target_size ||
	    (!s->has_pend && !memcmp(s->cur.bytes, next, s->target_size)))
		return;
	memcpy(s->pend.bytes, next, s->target_size);
	s->has_pend = 1;
	if ((pop_cls = objc_getClass("NSPopupMenuWindow")))
		mak4_popup_hold_begin(pop_cls);
	session_cancel_current(s, 1, 0);
}
static CGPoint
event_screen_pt(id ev)
{
	id w, scr;
	CGEventRef cg;
	CGPoint g;
	if (!ev)
		return MSG(CGPoint, CLS("NSEvent"), "mouseLocation");
	if ((w = MID(ev, "window")))
		return MSG1(CGPoint, w, "convertPointToScreen:", CGPoint,
		            MSG(CGPoint, ev, "locationInWindow"));
	if ((cg = MSG(CGEventRef, ev, "CGEvent")) &&
	    (scr = MID(mak4_screens(), "firstObject"))) {
		g = CGEventGetLocation(cg);
		return CGPointMake(g.x, CGRectGetMaxY(mak4_frame(scr)) - g.y);
	}
	return MSG(CGPoint, ev, "locationInWindow");
}
static unsigned long
event_button(id ev)
{
	unsigned long t = ev ? MSG(unsigned long, ev, "type") : 0UL;
	long b;
	if (t == 3UL || t == 4UL || t == 7UL)
		return 1UL;
	return (t == 25UL || t == 26UL || t == 27UL) &&
	                       (b = ML(ev, "buttonNumber")) > 0 ?
	               (unsigned long)b :
	               0UL;
}
static struct mak4_popup_session *
find_owner_session(id tr)
{
	size_t i;
	for (i = active_depth; i-- > 0;)
		if (session_owns_tracker(active_stack[i], tr))
			return active_stack[i];
	return NULL;
}
static void
ne_begin(id tr)
{
	struct mak4_popup_session *s = find_owner_session(tr);
	id tm;
	if (!s)
		return;
	mak4_assign(&s->tracker, tr);
	if ((!s->ops || !s->ops->active_menu) && (tm = tracker_menu(tr)))
		mak4_assign(&s->auto_menu, tm);
}
static int
ne_cancel(id m)
{
	size_t i;
	for (i = active_depth; i-- > 0;)
		if (!active_stack[i]->cancelling &&
		    session_owns_menu(active_stack[i], m)) {
			session_cancel_current(active_stack[i], 1, 0);
			return 1;
		}
	return 0;
}
static int
apply_hit(struct mak4_popup_session *s, int act, const void *next, id ev,
          CGPoint pt, unsigned long btn, double ts)
{
	if (act == MAK4_POPUP_HIT_SWITCH) {
		session_clear_repost(s);
		session_request_switch(s, next);
		return 1;
	}
	if (act == MAK4_POPUP_HIT_CANCEL) {
		mak4_popup_session_cancel(s, 1);
		return 1;
	}
	if (act == MAK4_POPUP_HIT_CANCEL_REPOST) {
		mak4_popup_session_cancel(s, 1);
		s->repost_pt = pt, s->repost_btn = btn, s->repost_ts = ts,
		s->repost_mods =
			ev ? MSG(unsigned long, ev, "modifierFlags") : 0UL,
		s->repost_at = mak4_uptime(), s->has_repost = 1;
		if (ev && MID(ev, "window"))
			mak4_assign(&s->repost_ev, ev);
		return 1;
	}
	return act == MAK4_POPUP_HIT_CONSUME;
}
static int
ne_mouse_ev(id tr, id ev, int down)
{
	struct mak4_popup_session *s = find_owner_session(tr);
	union mak4_popup_target_buf next;
	unsigned long btn, t;
	CGPoint pt;
	double ts;
	if (!s || !s->ops || !s->ops->hit_panel)
		return 0;
	if (!down && ev &&
	    ((t = MSG(unsigned long, ev, "type")) == 2UL || t == 4UL ||
	     t == 26UL))
		down = -1;
	pt = event_screen_pt(ev);
	btn = event_button(ev);
	ts = ev ? MD(ev, "timestamp") : 0.0, memset(&next, 0, sizeof(next));
	return apply_hit(
		s, s->ops->hit_panel(pt, down, btn, ts, next.bytes, s->ctx),
		next.bytes, ev, pt, btn, ts);
}
static int
ne_mouse(id tr, id ev)
{
	return ne_mouse_ev(tr, ev, 0);
}
static int
ne_down(id tr, id ev)
{
	return ne_mouse_ev(tr, ev, 1);
}
static int
ne_key(id tr, id ev)
{
	struct mak4_popup_session *s = find_owner_session(tr);
	union mak4_popup_target_buf next;
	if (!s || !s->ops || !s->ops->key_event)
		return 0;
	memset(&next, 0, sizeof(next));
	return apply_hit(s, s->ops->key_event(ev, next.bytes, s->ctx),
	                 next.bytes, ev, CGPointZero, 0UL,
	                 ev ? MD(ev, "timestamp") : 0.0);
}
static const struct Mak4NativeEventCalls session_ne_calls = {
	ne_mouse, ne_key, ne_begin, ne_cancel, ne_down
};
static void
loop_end(struct guard *g)
{
	struct mak4_popup_session *s = g ? g->s : NULL;
	id rev;
	CGPoint rpt;
	unsigned long rbtn, rmods;
	double rat, rts;
	int hrep;
	if (!s)
		return;
	if (g->flag && active_depth > 0 && active_stack[active_depth - 1] == s)
		active_stack[--active_depth] = NULL;
	if (active_depth == 0) {
		mak4_native_events_set_active(0);
		session_remove_ne();
	}
	mak4_popup_hold_end(1);
	rev = (id)s->repost_ev;
	s->repost_ev = 0;
	hrep = s->has_repost;
	rpt = s->repost_pt;
	rbtn = s->repost_btn;
	rmods = s->repost_mods;
	rat = s->repost_at;
	rts = s->repost_ts;
	session_clear_repost(s);
	if (g->ok && !s->active && hrep && rat > 0.0 &&
	    mak4_uptime() - rat < 1.0) {
		if (NSApp && rev && MID(rev, "window"))
			MV2(NSApp, "postEvent:atStart:", id, rev, BOOL, YES);
		else if (s->ops && s->ops->repost)
			s->ops->repost(rpt, rbtn, rmods, rts, s->ctx);
		else if (default_repost)
			default_repost(rpt, rbtn, rmods, rts,
			               default_repost_ctx);
	}
	mak4_rel(rev);
}
static void
iter_end(struct guard *g)
{
	struct mak4_popup_session *s = g ? g->s : NULL;
	if (!s)
		return;
	s->closed_at = mak4_uptime();
	session_clear_wake(s);
	mak4_assign(&s->tracker, 0);
	mak4_assign(&s->auto_menu, 0);
	if (!g->ok)
		s->has_pend = 0;
	if (!s->has_pend) {
		s->active = 0;
		mak4_popup_hold_end(1);
	}
	if (g->flag && s->ops && s->ops->on_state)
		s->ops->on_state(0, s->cur.bytes, s->ctx);
}
void
mak4_popup_session_init(struct mak4_popup_session *s,
                        const struct mak4_popup_session_ops *ops,
                        size_t target_size, void *ctx)
{
	if (!s)
		return;
	memset(s, 0, sizeof(*s));
	s->opened_at = s->closed_at = -1.0;
	if (ops && ops->present && target_size &&
	    target_size <= MAK4_POPUP_SESSION_TARGET_MAX) {
		s->ops = ops;
		s->ctx = ctx;
		s->target_size = target_size;
	}
}
void
mak4_popup_session_open(struct mak4_popup_session *s, const void *target)
{
	struct guard lg __attribute__((cleanup(loop_end))) = { 0, 0, 0 };
	if (!s || !s->ops || !s->ops->present || !target || !s->target_size ||
	    s->target_size > MAK4_POPUP_SESSION_TARGET_MAX)
		return;
	if (s->active)
		return session_request_switch(s, target);
	if (active_depth >= sizeof(active_stack) / sizeof(*active_stack))
		return;
	lg.s = s;
	active_stack[active_depth++] = s;
	lg.flag = 1;
	if (active_depth == 1)
		ne_installed |= mak4_native_events_install(&session_ne_calls);
	else if (ne_installed)
		mak4_native_events_set_active(1);
	memcpy(s->cur.bytes, target, s->target_size);
	session_clear_repost(s);
	s->active = 1;
	s->has_pend = 0;
	for (;;) {
		{
			struct guard ig
				__attribute__((cleanup(iter_end))) = { s, 0,
				                                       0 };
			s->opened_at = mak4_uptime();
			if (s->ops->on_state) {
				s->ops->on_state(1, s->cur.bytes, s->ctx);
				ig.flag = 1;
			}
			s->ops->present(s->cur.bytes, s->ctx);
			ig.ok = 1;
		}
		if (!s->has_pend)
			break;
		memcpy(s->cur.bytes, s->pend.bytes, s->target_size);
		s->has_pend = 0;
	}
	lg.ok = 1;
}
void
mak4_popup_session_cancel(struct mak4_popup_session *s, int instant)
{
	session_clear_repost(s);
	session_cancel_current(s, instant, 1);
}
int
mak4_popup_session_active(const struct mak4_popup_session *s)
{
	return s && s->active != 0;
}
double
mak4_popup_session_opened_at(const struct mak4_popup_session *s)
{
	return s ? s->opened_at : -1.0;
}
int
mak4_popup_session_has_pending(const struct mak4_popup_session *s)
{
	return s && s->has_pend;
}
void
mak4_popup_session_clear_pending(struct mak4_popup_session *s)
{
	if (s)
		s->has_pend = 0;
}
double
mak4_popup_session_closed_at(const struct mak4_popup_session *s)
{
	return s ? s->closed_at : -1.0;
}
const void *
mak4_popup_session_current(const struct mak4_popup_session *s)
{
	return s && s->active ? s->cur.bytes : NULL;
}
void
mak4_popup_session_teardown(struct mak4_popup_session *s)
{
	if (s && s->active)
		mak4_popup_session_cancel(s, 1);
	if (active_depth == 0) {
		mak4_popup_hold_remove();
		mak4_popup_anchor_clear();
		session_remove_ne();
	}
	if (s && !s->active) {
		session_clear_wake(s);
		session_clear_repost(s);
		s->has_pend = 0;
	}
}
int
mak4_popup_session_ready(const struct mak4_popup_session *s)
{
	return !((s && (s->active || s->wake_ev || s->repost_ev ||
	                s->has_repost)) ||
	         active_depth > 0) &&
	       session_remove_ne() && mak4_popup_hold_remove() &&
	       mak4_popup_anchor_clear();
}
void
mak4_popup_session_set_repost(void (*fn)(CGPoint, unsigned long, unsigned long,
                                         double, void *),
                              void *ctx)
{
	default_repost = fn;
	default_repost_ctx = ctx;
}
const struct Mak4NativeEventCalls *
mak4_popup_session_events(void)
{
	return &session_ne_calls;
}
