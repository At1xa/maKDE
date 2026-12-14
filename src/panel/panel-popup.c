#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdint.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>

#include "../objc-hook.h"
#include "../objc.h"
#include "../menubar/popup-anchor.h"
#include "../menubar/popup-menu.h"
#include "../menubar/popup-place.h"
#include "../menubar/popup-session.h"
#include "../menubar/remote.h"
#include "../util.h"
#include "ax-menu-view.h"
#include "composition-cache.h"
#include "panel-popup.h"
#include "remote-view.h"
#include "task-applet.h"

extern id NSApp;

#define PS_REMOTE(k) ((k) == MAK4_PS_MENU || (k) == MAK4_PS_TRAY)
#define PS_LOCAL(k) ((k) == MAK4_PS_APP || (k) == MAK4_PS_TRAY_LOCAL)
#define IS_CTX_CLICK(b, m) ((b) == 1UL || ((b) == 0UL && ((m) & (1UL << 18))))

typedef char mak4_panel_popup_target_fit
	[sizeof(struct mak4_panel_popup_target) <=
	                 MAK4_POPUP_SESSION_TARGET_MAX ?
	         1 :
	         -1];

static struct mak4_panel_popup_target
make_target(int kind, uint64_t idv, id view)
{
	return (struct mak4_panel_popup_target){ kind, 0, idv, view };
}

static int
ts_close(double a, double b)
{
	return a > 0.0 && b > 0.0 && fabs(a - b) < 0.01;
}

static long
nsint(id o)
{
	return o ? ML(o, "integerValue") : 0;
}

void
mak4_panel_popup_record_click(struct mak4_panel_popup *p, double ts)
{
	id ev = ts > 0.0 ? nil : (NSApp ? MID(NSApp, "currentEvent") : nil);
	double t = ts > 0.0 ? ts : (ev ? MD(ev, "timestamp") : 0.0);

	if (t > 0.0)
		p->direct_click_ts = t;
}

static void
set_active(struct mak4_panel_popup *p, enum mak4_popup_surface kind, pid_t pid,
           uint64_t idv, int has_id, id port)
{
	p->active.kind = kind;
	p->active.pid = pid;
	p->active.id = idv;
	p->active.has_id = has_id;
	mak4_assign_copy(&p->active.port, port);
}

static void
clear_active(struct mak4_panel_popup *p)
{
	if (PS_REMOTE(p->active.kind)) {
		p->last_pid = p->active.pid;
		p->last_closed_at = mak4_uptime();
	}
	set_active(p, MAK4_PS_NONE, 0, 0, 0, nil);
}

static void
clear_replay(struct mak4_panel_popup *p)
{
	mak4_assign(&p->replay.window, nil);
	mak4_assign(&p->replay.target_view, nil);
	memset(&p->replay, 0, sizeof(p->replay));
}

static void
cancel_defer_tmr(struct mak4_panel_popup *p)
{
	dispatch_source_t t = p->defer_tmr;

	p->deferred_gen++;
	p->deferred_pid = 0;
	if (t) {
		p->defer_tmr = NULL;
		dispatch_source_cancel(t);
		dispatch_release(t);
	}
}

void
mak4_panel_popup_dismiss(struct mak4_panel_popup *p)
{
	enum mak4_popup_surface kind = p->active.kind;
	pid_t pid = p->active.pid;
	id port = p->active.port ? (id)CFRetain(p->active.port) : nil;

	clear_replay(p);
	cancel_defer_tmr(p);
	if (kind != MAK4_PS_NONE)
		clear_active(p);
	if (PS_REMOTE(kind)) {
		if (p->ops && p->ops->dismiss_remote)
			p->ops->dismiss_remote(kind, pid, port, p->ctx);
	} else if (kind != MAK4_PS_NONE ||
	           mak4_popup_session_active(&p->session)) {
		mak4_popup_session_cancel(&p->session, 1);
	}
	mak4_rel(port);
}

void
mak4_panel_popup_teardown(struct mak4_panel_popup *p)
{
	mak4_panel_popup_dismiss(p);
	mak4_popup_session_teardown(&p->session);
	mak4_assign(&p->session_menu, nil);
	clear_active(p);
}

void
mak4_panel_popup_owner_exited(struct mak4_panel_popup *p, pid_t pid)
{
	if (p->active.pid == pid && PS_REMOTE(p->active.kind))
		clear_active(p);
}

void
mak4_panel_popup_prepare_click(struct mak4_panel_popup *p,
                               enum mak4_popup_surface kind, pid_t pid)
{
	enum mak4_popup_surface cur = p->active.kind;

	mak4_panel_popup_record_click(p, 0.0);
	if (cur == MAK4_PS_NONE || (PS_LOCAL(cur) && PS_LOCAL(kind)) ||
	    (PS_REMOTE(cur) && cur == kind && pid > 0 && p->active.pid == pid))
		return;
	/* Switching between two tray owners: keep the current popup visible
	 * until the target owner reports open=1 (with a 200ms fallback for
	 * toggle items that do not open a popup) to avoid an empty frame. */
	if (cur == MAK4_PS_TRAY && kind == MAK4_PS_TRAY && pid > 0) {
		uint64_t g = ++p->deferred_gen;
		pid_t old_pid = p->active.pid;
		dispatch_source_t t = p->defer_tmr;

		p->deferred_pid = old_pid;
		if (t) {
			p->defer_tmr = NULL;
			dispatch_source_cancel(t);
			dispatch_release(t);
		}
		if ((t = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0,
		                                0,
		                                dispatch_get_main_queue()))) {
			p->defer_tmr = t;
			dispatch_source_set_event_handler(t, ^{
			  if (p->defer_tmr == t) {
				  p->defer_tmr = NULL;
				  dispatch_source_cancel(t);
				  dispatch_release(t);
			  }
			  if (p->deferred_gen == g &&
			      p->active.kind == MAK4_PS_TRAY &&
			      p->active.pid == old_pid)
				  mak4_panel_popup_dismiss(p);
			});
			dispatch_source_set_timer(
				t,
				dispatch_time(DISPATCH_TIME_NOW,
				              200LL * NSEC_PER_MSEC),
				DISPATCH_TIME_FOREVER, 10LL * NSEC_PER_MSEC);
			dispatch_resume(t);
			return;
		}
	}
	mak4_panel_popup_dismiss(p);
}

static void
send_view_click(id win, id view, CGPoint pt, unsigned long btn,
                unsigned long mods, int send_up)
{
	typedef id (*mefn)(id, SEL, unsigned long, CGPoint, unsigned long,
	                   double, long, id, long, long, float);
	static const unsigned long t[2][3] = { { 1UL, 3UL, 25UL },
	                                       { 2UL, 4UL, 26UL } };
	static const char *const sel[2][3] = {
		{ "mouseDown:", "rightMouseDown:", "otherMouseDown:" },
		{ "mouseUp:", "rightMouseUp:", "otherMouseUp:" }
	};
	unsigned long bi = btn < 2UL ? btn : 2UL;
	CGPoint wpt =
		MSG1(CGPoint, win, "convertPointFromScreen:", CGPoint, pt);
	double now = mak4_uptime();
	long wn = mak4_winnum(win);
	SEL ms = MAK4_SEL(
		"mouseEventWithType:location:modifierFlags:timestamp:"
		"windowNumber:context:eventNumber:clickCount:pressure:");
	int ph;

	for (ph = 0; ph <= (send_up != 0); ph++) {
		id ev = ((mefn)objc_msgSend)(CLS("NSEvent"), ms, t[ph][bi],
		                             wpt, mods, now, wn, nil,
		                             (long)btn, 1L, ph ? 0.0f : 1.0f);
		if (ev)
			MSG1_SEL(void, view, sel_registerName(sel[ph][bi]), id,
			         ev);
	}
}

static id
target_view(id hit, id comp, int *kind_out)
{
	Class cs[3] = { mak4_task_button_class(),
	                mak4_remote_surface_view_class(),
	                mak4_ax_menu_view_class() };
	id v;
	int k;

	for (v = hit; v && v != comp; v = MID(v, "superview"))
		for (k = 0; k < 3; k++)
			if (cs[k] &&
			    MSG1(BOOL, v, "isKindOfClass:", id, (id)cs[k])) {
				*kind_out = k;
				return v;
			}
	return nil;
}

static void
exec_view_click(struct mak4_panel_popup *p, id win, id view, int kind,
                CGPoint pt, unsigned long btn, unsigned long mods, double ts,
                int open_local)
{
	if (kind == 0) {
		if (!MB(view, "isEnabled"))
			return;
		if (open_local && IS_CTX_CLICK(btn, mods))
			mak4_panel_popup_open_local(p, MAK4_PS_APP,
			                            (uint64_t)(uintptr_t)view,
			                            view, ts);
		else if (btn == 0UL)
			mak4_task_button_activate(view, mods);
	} else if (kind == 1) {
		if (open_local && mak4_remote_view_is_local_keyboard(view)) {
			if (btn == 0UL)
				mak4_panel_popup_open_local(
					p, MAK4_PS_TRAY_LOCAL,
					(uint64_t)ML(view, "sourceWindow"),
					view, ts);
		} else {
			send_view_click(win, view, pt, btn, mods, 1);
		}
	} else if (kind == 2 && btn == 0UL) {
		send_view_click(win, view, pt, 0UL, mods, 0);
	}
}

static void
handle_popup_click(struct mak4_panel_popup *p, id dict, pid_t pid)
{
	id xo = mak4_get(dict, "x"), yo = mak4_get(dict, "y"),
	   bo = mak4_get(dict, "btn"), mo = mak4_get(dict, "mods"),
	   to = mak4_get(dict, "ts"), fo = mak4_get(dict, "from");
	CGPoint pt;
	unsigned long btn, mods;
	double ts, now = mak4_uptime();
	int aok = p->active.pid == pid && PS_REMOTE(p->active.kind), from_menu;

	if (!p->ops->can_interact(p->ctx) ||
	    mak4_popup_session_active(&p->session) ||
	    !mak4_kind(xo, "NSNumber") || !mak4_kind(yo, "NSNumber") ||
	    (!aok && !(p->last_pid == pid && now - p->last_closed_at < 1.0)))
		return;
	if (aok)
		clear_active(p);
	pt = CGPointMake(mak4_double(xo), mak4_double(yo));
	btn = mak4_kind(bo, "NSNumber") ? (unsigned long)mak4_u64v(bo) : 0UL;
	mods = mak4_kind(mo, "NSNumber") ? (unsigned long)mak4_u64v(mo) : 0UL;
	ts = mak4_kind(to, "NSNumber") ? mak4_double(to) : 0.0;
	if (!isfinite(pt.x) || !isfinite(pt.y) ||
	    (ts > 0.0 && (now - ts > 1.0 || ts_close(ts, p->direct_click_ts) ||
	                  ts_close(ts, p->fwd_click_ts))))
		return;
	if (ts > 0.0)
		p->fwd_click_ts = ts;
	from_menu = mak4_kind(fo, "NSString") && mak4_eqs(fo, "menu");
	p->ops->schedule_main(
		"popupClick",
		^{
		  id w = nil, comp = nil, hit, v;
		  int k = -1;

		  if (!p->ops->can_interact(p->ctx) ||
		      mak4_popup_session_active(&p->session) ||
		      ts_close(ts, p->direct_click_ts) ||
		      !(hit = p->ops->hit_panel(pt, &w, &comp, p->ctx)) ||
		      !(v = target_view(hit, comp, &k)))
			  return;
		  if ((k == 1 && !from_menu &&
		       !mak4_remote_view_is_local_keyboard(v) &&
		       MSG(pid_t, v, "owner") == pid) ||
		      (k == 2 && from_menu && MSG(pid_t, v, "owner") == pid))
			  return;
		  exec_view_click(p, w, v, k, pt, btn, mods, ts, 1);
		},
		NULL, p->ctx);
}

void
mak4_panel_popup_handle_state(struct mak4_panel_popup *p, id obj,
                              pid_t verified_pid)
{
	id dict = mak4_kind(obj, "NSDictionary") ? obj :
	                                           mak4_remote_decode(obj),
	   po, ko, oo, io, pto;
	enum mak4_popup_surface kind;
	pid_t pid;
	int has_id;

	if (!mak4_kind(dict, "NSDictionary") ||
	    !mak4_kind((po = mak4_get(dict, "pid")), "NSNumber") ||
	    !mak4_kind((ko = mak4_get(dict, "kind")), "NSString") ||
	    (pid = (pid_t)nsint(po)) <= 0 ||
	    (verified_pid > 0 && pid != verified_pid))
		return;
	if (mak4_eqs(ko, "click")) {
		handle_popup_click(p, dict, pid);
		return;
	}
	if (!mak4_kind((oo = mak4_get(dict, "open")), "NSNumber") ||
	    (kind = mak4_eqs(ko, "menu") ? MAK4_PS_MENU :
	            mak4_eqs(ko, "tray") ? MAK4_PS_TRAY :
	                                   MAK4_PS_NONE) == MAK4_PS_NONE)
		return;
	io = mak4_get(dict, "id");
	has_id = mak4_kind(io, "NSNumber") != 0;
	pto = mak4_kind(mak4_get(dict, "port"), "NSString") ?
	              mak4_get(dict, "port") :
	              nil;
	if (nsint(oo)) {
		if (p->active.kind != MAK4_PS_NONE &&
		    !(p->active.kind == kind && p->active.pid == pid))
			mak4_panel_popup_dismiss(p);
		set_active(p, kind, pid, has_id ? mak4_u64v(io) : 0, has_id,
		           pto);
	} else if (p->active.kind == kind && p->active.pid == pid &&
	           (!p->active.has_id || !has_id ||
	            p->active.id == mak4_u64v(io) ||
	            (kind == MAK4_PS_MENU && !mak4_u64v(io)))) {
		clear_active(p);
	}
}

static void
set_replay(struct mak4_panel_popup *p, id win, id view, int kind, CGPoint pt,
           unsigned long btn, unsigned long mods)
{
	clear_replay(p);
	p->replay = (struct mak4_panel_popup_replay){ 1,  kind, nil, nil,
	                                              pt, btn,  mods };
	mak4_assign(&p->replay.window, win);
	mak4_assign(&p->replay.target_view, view);
}

static void
dispatch_replay(struct mak4_panel_popup *p)
{
	struct mak4_panel_popup_replay r;

	if (!p->replay.pending)
		return;
	r = p->replay;
	memset(&p->replay, 0, sizeof(p->replay));
	p->ops->schedule_main(
		"popupReplay",
		^{
		  if (p->ops->can_interact(p->ctx) &&
		      !mak4_popup_session_active(&p->session) && r.window &&
		      r.target_view &&
		      MID(r.target_view, "window") == r.window &&
		      mak4_visible(r.window))
			  exec_view_click(p, r.window, r.target_view, r.kind,
			                  r.screen_pt, r.btn, r.mods, 0.0, 0);
		},
		^{
		  mak4_rel(r.window);
		  mak4_rel(r.target_view);
		},
		p->ctx);
}

static void
popup_present(const void *target, void *ctx)
{
	struct mak4_panel_popup *p = ctx;
	const struct mak4_panel_popup_target *t = target;
	id view = t ? t->view : nil;

	if (!p->ops->can_interact(p->ctx) || !view ||
	    !p->ops->owns_view(t->kind, view, p->ctx))
		return;
	CFRetain(view);
	mak4_try_log("panel popup present", ^{
	  struct mak4_popup_anchor a = { 0 };
	  id m = t->kind == MAK4_PS_APP ?
		         mak4_task_button_popup(view, NULL) :
		 t->kind == MAK4_PS_TRAY_LOCAL ?
		         mak4_remote_view_keyboard_popup(view, NULL) :
		         nil;
	  id win = MID(view, "window");

	  if (m && win &&
	      mak4_popup_view_anchor(view, mak4_panel_popup_edge(win),
		                     mak4_panel_popup_spacing(win), &a)) {
		  mak4_assign(&p->session_menu, m);
		  mak4_popup_menu_present_anchored(m, &a);
	  }
	});
	mak4_assign(&p->session_menu, nil);
	CFRelease(view);
}

static id
popup_active_menu(const void *t, void *ctx)
{
	struct mak4_panel_popup *p = ctx;

	(void)t;
	return p->session_menu;
}

static int
popup_owns_menu(id menu, void *ctx)
{
	struct mak4_panel_popup *p = ctx;
	id sm = p->session_menu;

	for (; menu && sm; menu = MID(menu, "supermenu"))
		if (menu == sm)
			return 1;
	return 0;
}

static void
popup_on_state(int open, const void *target, void *ctx)
{
	struct mak4_panel_popup *p = ctx;
	const struct mak4_panel_popup_target *t = target;

	if (!t)
		return;
	if (open) {
		set_active(p, (enum mak4_popup_surface)t->kind, getpid(),
		           t->id, 1, nil);
	} else {
		p->last_closed = *t;
		if (!mak4_popup_session_active(&p->session) &&
		    p->active.kind == (enum mak4_popup_surface)t->kind &&
		    p->active.pid == getpid() && p->active.id == t->id)
			clear_active(p);
	}
}

static int
popup_hit_panel(CGPoint pt, int down, unsigned long btn, double ts,
                void *next_out, void *ctx)
{
	struct mak4_panel_popup *p = ctx;
	const struct mak4_panel_popup_target *cur =
		mak4_popup_session_current(&p->session);
	struct mak4_panel_popup_target *nx = next_out;
	id w = nil, comp = nil, hit, v;
	double opened_at;
	unsigned long mods;
	int k = -1, sk;

	if (down != 1)
		return MAK4_POPUP_HIT_PASS;
	opened_at = mak4_popup_session_opened_at(&p->session);
	if (ts > 0.0 && opened_at > 0.0 && ts < opened_at &&
	    opened_at - ts < 2.0)
		return MAK4_POPUP_HIT_CONSUME;
	mods = MSG(unsigned long, CLS("NSEvent"), "modifierFlags");
	if (!(hit = p->ops->hit_panel(pt, &w, &comp, p->ctx)) && !w)
		return MAK4_POPUP_HIT_PASS;
	if (!(v = target_view(hit, comp, &k))) {
		clear_replay(p);
		return MAK4_POPUP_HIT_CANCEL;
	}
	if (k == 2 || (k == 0 && !IS_CTX_CLICK(btn, mods)) ||
	    (k == 1 && !mak4_remote_view_is_local_keyboard(v))) {
		if (k == 1 || btn == 0UL)
			set_replay(p, w, v, k, pt, btn, mods);
		else
			clear_replay(p);
		return MAK4_POPUP_HIT_CANCEL;
	}
	clear_replay(p);
	sk = k == 0 ? MAK4_PS_APP : MAK4_PS_TRAY_LOCAL;
	if ((cur && cur->kind == sk && cur->view == v) ||
	    (k == 0 ? !MB(v, "isEnabled") : btn != 0UL))
		return MAK4_POPUP_HIT_CANCEL;
	*nx = make_target(sk,
	                  k == 0 ? (uint64_t)(uintptr_t)v :
	                           (uint64_t)ML(v, "sourceWindow"),
	                  v);
	return MAK4_POPUP_HIT_SWITCH;
}

static const struct mak4_popup_session_ops session_ops = {
	popup_present, popup_active_menu, popup_hit_panel,
	NULL,          popup_on_state,    popup_owns_menu,
	NULL
};

void
mak4_panel_popup_init(struct mak4_panel_popup *p,
                      const struct mak4_panel_popup_ops *ops, void *ctx)
{
	p->ops = ops;
	p->ctx = ctx;
	mak4_popup_session_init(&p->session, &session_ops,
	                        sizeof(struct mak4_panel_popup_target), p);
}

int
mak4_panel_popup_open_local(struct mak4_panel_popup *p,
                            enum mak4_popup_surface kind, uint64_t idv,
                            id view, double ev_ts)
{
	struct mak4_panel_popup_target t;
	double closed_at;

	if (!p->ops->can_interact(p->ctx) || !view)
		return 0;
	mak4_panel_popup_record_click(p, ev_ts);
	t = make_target((int)kind, idv, view);
	closed_at = mak4_popup_session_closed_at(&p->session);
	if (!mak4_popup_session_active(&p->session) && ev_ts > 0.0 &&
	    closed_at > 0.0 && ev_ts <= closed_at && closed_at - ev_ts < 2.0 &&
	    p->last_closed.kind == t.kind && p->last_closed.view == t.view &&
	    p->last_closed.id == t.id)
		return 0;
	mak4_panel_popup_prepare_click(p, kind, getpid());
	clear_replay(p);
	if (p->ops->retain)
		p->ops->retain(p->ctx);
	mak4_popup_session_open(&p->session, &t);
	dispatch_replay(p);
	if (p->ops->release)
		p->ops->release(p->ctx);
	return 1;
}
