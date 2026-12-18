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
#include "../menubar/popup-place.h"
#include "../menubar/popup-session.h"
#include "../menubar/remote.h"
#include "../util.h"
#include "composition-cache.h"
#include "global-menu-widget.h"
#include "icon-task-manager.h"
#include "panel-popup.h"
#include "tray-item-view.h"

extern id NSApp;

#define PS_REMOTE(k) ((k) == MKD_PS_MENU || (k) == MKD_PS_TRAY)
#define PS_LOCAL(k) ((k) == MKD_PS_APP || (k) == MKD_PS_TRAY_LOCAL)
#define IS_CTX_CLICK(b, m) ((b) == 1UL || ((b) == 0UL && ((m) & (1UL << 18))))

typedef char mkd_panel_popup_target_fit
	[sizeof(struct mkd_panel_popup_target) <=
	                 MKD_POPUP_SESSION_TARGET_MAX ?
	         1 :
	         -1];

static struct mkd_panel_popup_target
make_target(int kind, uint64_t idv, id view)
{
	return (struct mkd_panel_popup_target){ kind, 0, idv, view };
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
mkd_panel_popup_record_click(struct mkd_panel_popup *p, double ts)
{
	id ev = ts > 0.0 ? nil : (NSApp ? MID(NSApp, "currentEvent") : nil);
	double t = ts > 0.0 ? ts : (ev ? MD(ev, "timestamp") : 0.0);

	if (t > 0.0)
		p->direct_click_ts = t;
}

static void
set_active_ex(struct mkd_panel_popup *p, enum mkd_popup_surface kind,
              pid_t pid, uint64_t idv, int has_id, id port, int notify)
{
	int changed = p->active.kind != kind || p->active.pid != pid ||
	              p->active.id != idv || p->active.has_id != has_id;

	p->active.kind = kind;
	p->active.pid = pid;
	p->active.id = idv;
	p->active.has_id = has_id;
	mkd_assign_copy(&p->active.port, port);
	if (notify && changed && p->ops && p->ops->on_active_changed)
		p->ops->on_active_changed(&p->active, p->ctx);
}

static void
set_active(struct mkd_panel_popup *p, enum mkd_popup_surface kind, pid_t pid,
           uint64_t idv, int has_id, id port)
{
	set_active_ex(p, kind, pid, idv, has_id, port, 1);
}

static void
clear_active_ex(struct mkd_panel_popup *p, int notify)
{
	if (p->active.kind == MKD_PS_MENU)
		mkd_global_menu_anchor_disarm(p->active.pid);
	if (PS_REMOTE(p->active.kind)) {
		p->last_pid = p->active.pid;
		p->last_closed_at = mkd_uptime();
	}
	set_active_ex(p, MKD_PS_NONE, 0, 0, 0, nil, notify);
}

static void
clear_active(struct mkd_panel_popup *p)
{
	clear_active_ex(p, 1);
}

static void
clear_replay(struct mkd_panel_popup *p)
{
	mkd_assign(&p->replay.window, nil);
	mkd_assign(&p->replay.target_view, nil);
	memset(&p->replay, 0, sizeof(p->replay));
}

static void
cancel_defer_tmr(struct mkd_panel_popup *p)
{
	dispatch_source_t t = p->defer_tmr;

	p->deferred_gen++;
	if (t) {
		p->defer_tmr = NULL;
		dispatch_source_cancel(t);
		dispatch_release(t);
	}
}

static void
dismiss_internal(struct mkd_panel_popup *p, int notify)
{
	enum mkd_popup_surface kind = p->active.kind;
	pid_t pid = p->active.pid;
	id port = p->active.port ? (id)CFRetain(p->active.port) : nil;

	clear_replay(p);
	cancel_defer_tmr(p);
	if (kind != MKD_PS_NONE)
		clear_active_ex(p, notify);
	if (PS_REMOTE(kind)) {
		if (p->ops && p->ops->dismiss_remote)
			p->ops->dismiss_remote(kind, pid, port, p->ctx);
	} else if (kind != MKD_PS_NONE ||
	           mkd_popup_session_active(&p->session)) {
		mkd_popup_session_cancel(&p->session, 1);
	}
	mkd_rel(port);
}

void
mkd_panel_popup_dismiss(struct mkd_panel_popup *p)
{
	dismiss_internal(p, 1);
}

void
mkd_panel_popup_teardown(struct mkd_panel_popup *p)
{
	mkd_panel_popup_dismiss(p);
	mkd_popup_session_teardown(&p->session);
	mkd_assign(&p->session_menu, nil);
	clear_active(p);
}

void
mkd_panel_popup_owner_exited(struct mkd_panel_popup *p, pid_t pid)
{
	if (p->active.pid == pid && PS_REMOTE(p->active.kind))
		clear_active(p);
}

void
mkd_panel_popup_prepare_click(struct mkd_panel_popup *p,
                              enum mkd_popup_surface kind, pid_t pid,
                              uint64_t idv)
{
	enum mkd_popup_surface cur = p->active.kind;

	mkd_panel_popup_record_click(p, 0.0);
	/* Returning to the original owner supersedes a pending switch. */
	cancel_defer_tmr(p);
	if (kind == MKD_PS_MENU && idv) {
		if (cur != MKD_PS_NONE &&
		    (cur != kind || p->active.pid != pid))
			dismiss_internal(p, 1);
		set_active(p, kind, pid, idv, 1, nil);
		return;
	}
	if (cur == MKD_PS_NONE || (PS_LOCAL(cur) && PS_LOCAL(kind)) ||
	    (PS_REMOTE(cur) && cur == kind && pid > 0 && p->active.pid == pid))
		return;
	if (kind == MKD_PS_TRAY_LOCAL) {
		dismiss_internal(p, 0);
		return;
	}
	/* Switching between two tray owners: keep the current popup visible
	 * until the target owner reports open=1 (with a 200ms timeout for
	 * toggle items that do not open a popup) to avoid an empty frame. */
	if (cur == MKD_PS_TRAY && kind == MKD_PS_TRAY && pid > 0) {
		uint64_t g;
		pid_t old_pid = p->active.pid;
		dispatch_source_t t;

		g = p->deferred_gen;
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
			      p->active.kind == MKD_PS_TRAY &&
			      p->active.pid == old_pid)
				  mkd_panel_popup_dismiss(p);
			});
			dispatch_source_set_timer(
				t,
				dispatch_time(DISPATCH_TIME_NOW,
				              (int64_t)MKD_POPUP_HOLD_MS *
				                      NSEC_PER_MSEC),
				DISPATCH_TIME_FOREVER, 10LL * NSEC_PER_MSEC);
			dispatch_resume(t);
			return;
		}
	}
	mkd_panel_popup_dismiss(p);
}

static void
send_view_click(id win, id view, CGPoint pt, unsigned long btn,
                unsigned long mods, int send_up)
{
	typedef id (*mefn)(id, SEL, unsigned long, CGPoint, unsigned long,
	                   double, long, id, long, long, float);
	static const unsigned long t[2][3] = { { 1UL, 3UL, 25UL },
	                                       { 2UL, 4UL, 26UL } };
	SEL sel[2][3];
	unsigned long bi = btn < 2UL ? btn : 2UL;
	CGPoint wpt =
		MSG1(CGPoint, win, "convertPointFromScreen:", CGPoint, pt);
	double now = mkd_uptime();
	long wn = mkd_winnum(win);
	SEL ms = MKD_SEL(
		"mouseEventWithType:location:modifierFlags:timestamp:"
		"windowNumber:context:eventNumber:clickCount:pressure:");
	int ph;

	sel[0][0] = MKD_SEL("mouseDown:");
	sel[0][1] = MKD_SEL("rightMouseDown:");
	sel[0][2] = MKD_SEL("otherMouseDown:");
	sel[1][0] = MKD_SEL("mouseUp:");
	sel[1][1] = MKD_SEL("rightMouseUp:");
	sel[1][2] = MKD_SEL("otherMouseUp:");
	for (ph = 0; ph <= (send_up != 0); ph++) {
		id ev = ((mefn)objc_msgSend)(CLS("NSEvent"), ms, t[ph][bi],
		                             wpt, mods, now, wn, nil,
		                             (long)btn, 1L, ph ? 0.0f : 1.0f);
		if (ev)
			MSG1_SEL(void, view, sel[ph][bi], id, ev);
	}
}

static id
target_view(id hit, id comp, int *kind_out)
{
	Class cs[3] = { mkd_icon_task_button_class(),
	                mkd_tray_item_view_class(),
	                mkd_global_menu_widget_class() };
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
exec_view_click(struct mkd_panel_popup *p, id win, id view, int kind,
                CGPoint pt, unsigned long btn, unsigned long mods, double ts,
                int open_local)
{
	if (kind == 0) {
		if (!MB(view, "isEnabled"))
			return;
		if (open_local && IS_CTX_CLICK(btn, mods))
			mkd_panel_popup_open_local(p, MKD_PS_APP,
			                            (uint64_t)(uintptr_t)view,
			                            view, ts);
		else if (btn == 0UL)
			mkd_icon_task_button_activate(view, mods);
	} else if (kind == 1) {
		if (open_local && mkd_tray_item_is_local_keyboard(view)) {
			if (btn == 0UL)
				mkd_panel_popup_open_local(
					p, MKD_PS_TRAY_LOCAL,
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
handle_popup_click(struct mkd_panel_popup *p, id dict, pid_t pid)
{
	id xo = mkd_get(dict, "x"), yo = mkd_get(dict, "y"),
	   bo = mkd_get(dict, "btn"), mo = mkd_get(dict, "mods"),
	   to = mkd_get(dict, "ts"), fo = mkd_get(dict, "from");
	CGPoint pt;
	unsigned long btn, mods;
	double ts, now = mkd_uptime();
	int aok = p->active.pid == pid && PS_REMOTE(p->active.kind), from_menu;

	if (!p->ops->can_interact(p->ctx) ||
	    mkd_popup_session_active(&p->session) ||
	    !mkd_kind(xo, "NSNumber") || !mkd_kind(yo, "NSNumber") ||
	    (!aok && !(p->last_pid == pid && now - p->last_closed_at < 1.0)))
		return;
	if (aok && p->active.kind != MKD_PS_TRAY)
		clear_active(p);
	pt = CGPointMake(mkd_double(xo), mkd_double(yo));
	btn = mkd_kind(bo, "NSNumber") ? (unsigned long)mkd_u64v(bo) : 0UL;
	mods = mkd_kind(mo, "NSNumber") ? (unsigned long)mkd_u64v(mo) : 0UL;
	ts = mkd_kind(to, "NSNumber") ? mkd_double(to) : 0.0;
	if (!isfinite(pt.x) || !isfinite(pt.y) ||
	    (ts > 0.0 && (now - ts > 1.0 || ts_close(ts, p->direct_click_ts) ||
	                  ts_close(ts, p->fwd_click_ts))))
		return;
	if (ts > 0.0)
		p->fwd_click_ts = ts;
	from_menu = mkd_kind(fo, "NSString") && mkd_eqs(fo, "menu");
	p->ops->schedule_main(
		"popupClick",
		^{
		  id w = nil, comp = nil, hit, v;
		  int k = -1;

		  if (!p->ops->can_interact(p->ctx) ||
		      mkd_popup_session_active(&p->session) ||
		      ts_close(ts, p->direct_click_ts) ||
		      !(hit = p->ops->hit_panel(pt, &w, &comp, p->ctx)) ||
		      !(v = target_view(hit, comp, &k)))
			  return;
		  if ((k == 1 && !from_menu &&
		       !mkd_tray_item_is_local_keyboard(v) &&
		       MSG(pid_t, v, "owner") == pid) ||
		      (k == 2 && from_menu && MSG(pid_t, v, "owner") == pid))
			  return;
		  exec_view_click(p, w, v, k, pt, btn, mods, ts, 1);
		},
		NULL, p->ctx);
}

void
mkd_panel_popup_handle_state(struct mkd_panel_popup *p, id obj,
                              pid_t verified_pid)
{
	id dict = mkd_kind(obj, "NSDictionary") ? obj :
	                                           mkd_remote_decode(obj),
	   po, ko, oo, io, pto;
	enum mkd_popup_surface kind;
	pid_t pid;
	int has_id;

	if (!mkd_kind(dict, "NSDictionary") ||
	    !mkd_kind((po = mkd_get(dict, "pid")), "NSNumber") ||
	    !mkd_kind((ko = mkd_get(dict, "kind")), "NSString") ||
	    (pid = (pid_t)nsint(po)) <= 0 ||
	    (verified_pid > 0 && pid != verified_pid))
		return;
	if (mkd_eqs(ko, "click")) {
		handle_popup_click(p, dict, pid);
		return;
	}
	if (mkd_eqs(ko, "navigate")) {
		id dir = mkd_get(dict, "direction");

		io = mkd_get(dict, "id");
		if (mkd_kind(dir, "NSNumber") && mkd_kind(io, "NSNumber"))
			mkd_global_menu_navigate(pid, mkd_u64v(io),
			                         nsint(dir));
		return;
	}
	if (mkd_eqs(ko, "menu-ack")) {
		id gen = mkd_get(dict, "gen"), ok = mkd_get(dict, "ok");

		io = mkd_get(dict, "id");
		if (mkd_kind(io, "NSNumber") && mkd_kind(gen, "NSNumber") &&
		    mkd_kind(ok, "NSNumber"))
			mkd_global_menu_ack(pid, mkd_u64v(io), mkd_u64v(gen),
			                    nsint(ok) != 0);
		return;
	}
	if (!mkd_kind((oo = mkd_get(dict, "open")), "NSNumber") ||
	    (kind = mkd_eqs(ko, "menu") ? MKD_PS_MENU :
	            mkd_eqs(ko, "tray") ? MKD_PS_TRAY :
	                                   MKD_PS_NONE) == MKD_PS_NONE)
		return;
	io = mkd_get(dict, "id");
	has_id = mkd_kind(io, "NSNumber") != 0;
	/* Only a local click starts tracking. An old reply must never end
	 * a later click, even on the same title. */
	if (kind == MKD_PS_MENU) {
		if (!nsint(oo) && has_id && p->active.kind == kind &&
		    p->active.pid == pid && p->active.id == mkd_u64v(io))
			clear_active(p);
		return;
	}
	pto = mkd_kind(mkd_get(dict, "port"), "NSString") ?
	              mkd_get(dict, "port") :
	              nil;
	if (nsint(oo)) {
		if (p->active.kind != MKD_PS_NONE &&
		    !(p->active.kind == kind && p->active.pid == pid))
			dismiss_internal(p, 0);
		set_active(p, kind, pid, has_id ? mkd_u64v(io) : 0, has_id,
		           pto);
	} else if (p->active.kind == kind && p->active.pid == pid &&
	           (!p->active.has_id || !has_id ||
	            p->active.id == mkd_u64v(io))) {
		clear_active(p);
	}
}

static void
set_replay(struct mkd_panel_popup *p, id win, id view, int kind, CGPoint pt,
           unsigned long btn, unsigned long mods)
{
	clear_replay(p);
	p->replay = (struct mkd_panel_popup_replay){ 1,  kind, nil, nil,
	                                              pt, btn,  mods };
	mkd_assign(&p->replay.window, win);
	mkd_assign(&p->replay.target_view, view);
}

static void
dispatch_replay(struct mkd_panel_popup *p)
{
	struct mkd_panel_popup_replay r;

	if (!p->replay.pending)
		return;
	r = p->replay;
	memset(&p->replay, 0, sizeof(p->replay));
	p->ops->schedule_main(
		"popupReplay",
		^{
		  if (p->ops->can_interact(p->ctx) &&
		      !mkd_popup_session_active(&p->session) && r.window &&
		      r.target_view &&
		      MID(r.target_view, "window") == r.window &&
		      mkd_visible(r.window))
			  exec_view_click(p, r.window, r.target_view, r.kind,
			                  r.screen_pt, r.btn, r.mods, 0.0, 0);
		},
		^{
		  mkd_rel(r.window);
		  mkd_rel(r.target_view);
		},
		p->ctx);
}

static void
popup_present(const void *target, void *ctx)
{
	struct mkd_panel_popup *p = ctx;
	const struct mkd_panel_popup_target *t = target;
	id view = t ? t->view : nil;

	if (!p->ops->can_interact(p->ctx) || !view ||
	    !p->ops->owns_view(t->kind, view, p->ctx))
		return;
	CFRetain(view);
	mkd_try_log("panel popup present", ^{
	  struct mkd_popup_anchor a = { 0 };
	  id m = t->kind == MKD_PS_APP ?
		         mkd_icon_task_button_popup(view, NULL) :
		 t->kind == MKD_PS_TRAY_LOCAL ?
		         mkd_tray_item_keyboard_popup(view, NULL) :
		         nil;
	  id win = MID(view, "window");

	  if (m && win &&
	      mkd_popup_view_anchor(view, mkd_panel_popup_edge(win),
		                     mkd_panel_popup_spacing(win), &a)) {
		  mkd_assign(&p->session_menu, m);
		  mkd_popup_menu_present_anchored(m, &a);
	  }
	});
	mkd_assign(&p->session_menu, nil);
	CFRelease(view);
}

static id
popup_active_menu(const void *t, void *ctx)
{
	struct mkd_panel_popup *p = ctx;

	(void)t;
	return p->session_menu;
}

static int
popup_owns_menu(id menu, void *ctx)
{
	struct mkd_panel_popup *p = ctx;
	id sm = p->session_menu;

	for (; menu && sm; menu = MID(menu, "supermenu"))
		if (menu == sm)
			return 1;
	return 0;
}

static void
popup_on_state(int open, const void *target, void *ctx)
{
	struct mkd_panel_popup *p = ctx;
	const struct mkd_panel_popup_target *t = target;

	if (!t)
		return;
	if (open) {
		set_active(p, (enum mkd_popup_surface)t->kind, getpid(),
		           t->id, 1, nil);
	} else {
		p->last_closed = *t;
		if (!mkd_popup_session_active(&p->session) &&
		    p->active.kind == (enum mkd_popup_surface)t->kind &&
		    p->active.pid == getpid() && p->active.id == t->id)
			clear_active(p);
	}
}

static int
popup_hit_panel(CGPoint pt, int down, unsigned long btn, double ts,
                void *next_out, void *ctx)
{
	struct mkd_panel_popup *p = ctx;
	const struct mkd_panel_popup_target *cur =
		mkd_popup_session_current(&p->session);
	struct mkd_panel_popup_target *nx = next_out;
	id w = nil, comp = nil, hit, v;
	double opened_at;
	unsigned long mods;
	int k = -1, sk;

	if (down != 1)
		return MKD_POPUP_HIT_PASS;
	opened_at = mkd_popup_session_opened_at(&p->session);
	if (ts > 0.0 && opened_at > 0.0 && ts < opened_at &&
	    opened_at - ts < 2.0)
		return MKD_POPUP_HIT_CONSUME;
	mods = MSG(unsigned long, CLS("NSEvent"), "modifierFlags");
	if (!(hit = p->ops->hit_panel(pt, &w, &comp, p->ctx)) && !w)
		return MKD_POPUP_HIT_PASS;
	if (!(v = target_view(hit, comp, &k))) {
		clear_replay(p);
		return MKD_POPUP_HIT_CANCEL;
	}
	if (k == 2 || (k == 0 && !IS_CTX_CLICK(btn, mods)) ||
	    (k == 1 && !mkd_tray_item_is_local_keyboard(v))) {
		if (k == 1 || btn == 0UL)
			set_replay(p, w, v, k, pt, btn, mods);
		else
			clear_replay(p);
		return MKD_POPUP_HIT_CANCEL;
	}
	clear_replay(p);
	sk = k == 0 ? MKD_PS_APP : MKD_PS_TRAY_LOCAL;
	if ((cur && cur->kind == sk && cur->view == v) ||
	    (k == 0 ? !MB(v, "isEnabled") : btn != 0UL))
		return MKD_POPUP_HIT_CANCEL;
	*nx = make_target(sk,
	                  k == 0 ? (uint64_t)(uintptr_t)v :
	                           (uint64_t)ML(v, "sourceWindow"),
	                  v);
	return MKD_POPUP_HIT_SWITCH;
}

static const struct mkd_popup_session_ops session_ops = {
	popup_present, popup_active_menu, popup_hit_panel,
	NULL,          popup_on_state,    popup_owns_menu,
	NULL
};

void
mkd_panel_popup_init(struct mkd_panel_popup *p,
                      const struct mkd_panel_popup_ops *ops, void *ctx)
{
	p->ops = ops;
	p->ctx = ctx;
	mkd_popup_session_init(&p->session, &session_ops,
	                        sizeof(struct mkd_panel_popup_target), p);
}

int
mkd_panel_popup_open_local(struct mkd_panel_popup *p,
                            enum mkd_popup_surface kind, uint64_t idv,
                            id view, double ev_ts)
{
	struct mkd_panel_popup_target t;
	double closed_at;

	if (!p->ops->can_interact(p->ctx) || !view)
		return 0;
	mkd_panel_popup_record_click(p, ev_ts);
	t = make_target((int)kind, idv, view);
	closed_at = mkd_popup_session_closed_at(&p->session);
	if (!mkd_popup_session_active(&p->session) && ev_ts > 0.0 &&
	    closed_at > 0.0 && ev_ts <= closed_at && closed_at - ev_ts < 2.0 &&
	    p->last_closed.kind == t.kind && p->last_closed.view == t.view &&
	    p->last_closed.id == t.id)
		return 0;
	mkd_panel_popup_prepare_click(p, kind, getpid(), idv);
	clear_replay(p);
	if (p->ops->retain)
		p->ops->retain(p->ctx);
	mkd_popup_session_open(&p->session, &t);
	dispatch_replay(p);
	if (p->ops->release)
		p->ops->release(p->ctx);
	return 1;
}
