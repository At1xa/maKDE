/* System Tray item click/event replay, popups and slot views. */
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <mach/mach.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../inject/calls.h"
#include "../objc-hook.h"
#include "../objc.h"
#include "../util.h"
#include "native-events.h"
#include "panel-geometry.h"
#include "popup-anchor.h"
#include "popup-hold.h"
#include "popup-place.h"
#include "popup-session.h"
#include "remote.h"
#include "spaces.h"
#include "status-ax.h"
#include "status-events.h"
#include "status-lifecycle.h"
#include "status-model.h"
#include "status-render.h"
#include "status-transport.h"
#include "status-windows.h"
#include "surface.h"
#include "status-internal.h"

#define present(e, p) present_at((e), (p), -1.0)
static void setact(id, int);
static int present_at(id, id, double);
static void deliv(id, struct mkd_status_input);
static int prsc(id, int, double);

id
pop_detach(id pop)
{
	id tk = pop ? mkd_assoc(pop, (&mkd_st.pkkey)) : nil,
	   pa = pop ? mkd_assoc(pop, (&mkd_st.pankey)) : nil,
	   en = pop && mkd_st.pops ? MSG1(id, mkd_st.pops, "objectForKey:", id, pop) : nil;
	uint64_t idv = en ? IDV(en) : 0;
	if (tk)
		mkd_st_obs_del(mkd_nc(), tk),
			mkd_setassoc(pop, (&mkd_st.pkkey), nil);
	if (pa)
		MV1(pop, "setAnimates:", BOOL, mkd_flag(pa)),
			mkd_setassoc(pop, (&mkd_st.pankey), nil);
	if (pop && mkd_st.pops)
		mkd_del(mkd_st.pops, pop);
	if (en)
		emit_popup_state(idv, 0);
	return en;
}
CGRect
vslot(id rt, CGRect sl, id *an_out)
{
	id e = rowner(rt),
	   an = mkd_st.ancs ? MSG1(id, mkd_st.ancs, "objectForKey:", id, rt) : 0;
	struct mkd_popup_anchor anc;
	if (e && !mkd_empty_rect(sl) && isfinite(DT(e)->pedge)) {
		anc = entry_anchor(e);
		if (!anc.top) {
			if (anc.edge > CGRectGetMaxY(sl))
				sl.size.height = anc.edge - sl.origin.y;
		} else if (anc.edge < CGRectGetMinY(sl)) {
			sl.size.height += CGRectGetMinY(sl) - anc.edge;
			sl.origin.y = anc.edge;
		}
	}
	if (an && !mkd_empty_rect(sl) &&
	    !CGRectEqualToRect(mkd_frame(an), sl))
		MV2(an, "setFrame:display:", CGRect, sl, BOOL, NO);
	if (an_out)
		*an_out = an;
	return sl;
}
void
close_pops(id skip)
{
	id ks, p;
	unsigned long i, n;
	if (!mkd_st.pops)
		return;
	ks = mkd_map_keys(mkd_st.pops);
	for (i = 0, n = mkd_count(ks); i < n; i++)
		if ((p = mkd_at(ks, i)) != skip)
			MV1(p, "performClose:", id, nil);
}
void
v_pop(id s, SEL c, CGRect r, id v, unsigned long edge)
{
	static const struct mkd_method_desc asp[] = {
		{ "isVisible", (IMP)v_yes, NULL },
		{ "canBecomeKeyWindow", (IMP)v_no, NULL },
		{ "dealloc", (IMP)v_agone, NULL },
	};
	id rt, an = 0, e = 0, tok, pvc, pv, pw;
	struct entry *d;
	CGRect sl, wf;
	struct mkd_popup_anchor anc;
	struct PopupMargin zm = { 0, 0, 0, 0 };
	CGPoint pt;
	int bot;
	mkd_status_compact_cancel();
	if (!(e = v_ent(v)))
		goto orig;
	d = DT(e), rt = d->root, sl = dslot(e);
	if (mkd_empty_rect(sl))
		return;
	if (mkd_popup_session_active(&mkd_st.st_sess))
		mkd_popup_session_cancel(&mkd_st.st_sess, 1);
	sl = vslot(rt, sl, &an);
	if (!an) {
		if (!mk_cls(&mkd_st.a_cls, "NSWindow", "MKDStatusAnchor", 0, asp,
		            LEN(asp), NULL) ||
		    !(an = MID((id)mkd_st.a_cls, "alloc")))
			return;
		mkd_st.a_live++;
		if (!(an = MSG4(id, an,
		                "initWithContentRect:styleMask:backing:defer:",
		                CGRect, sl, unsigned long, 0UL, unsigned long,
		                2UL, BOOL, YES)))
			return;
		MV1(an, "setReleasedWhenClosed:", BOOL, NO),
			mkd_set(mkd_st.ancs, rt, an), CFRelease(an);
	}
	MV1(an, "setLevel:", long, (long)(kCGStatusWindowLevel + 2));
	if (d->rast && !mkd_assoc(s, (&mkd_st.pkkey))) {
		mkd_setassoc(s, (&mkd_st.pankey), mkd_boolean(MB(s, "animates"))),
			MV1(s, "setAnimates:", BOOL, NO);
		d->popc++, d->open = YES;
		if (!mkd_st.pops)
			mkd_assign((&mkd_st.pops), MC("NSMapTable",
			                        "weakToWeakObjectsMapTable"));
		mkd_set(mkd_st.pops, s, e);
		if ((tok = mkd_st_obs_add(
			     mkd_nc(), NSPopoverDidCloseNotification, s, 0,
			     ^(id n) {
			       id en = pop_detach(MID(n, "object"));
			       struct entry *ed;
			       if (!en || !mkd_has(mkd_st.ents, en))
				       return;
			       ed = DT(en), ed->popc -= !!ed->popc,
			       ed->open = ed->popc > 0;
			       if (mkd_st.inst && !ed->open)
				       ed->hov = ed->svis &&
				                 CGRectContainsPoint(
							 ed->pslot,
							 MSG(CGPoint,
							     CLS("NSEvent"),
							     "mouseLocation")),
				       setact(en, ed->hov);
			     })))
			mkd_setassoc(s, (&mkd_st.pkkey), tok);
	}
	r = MSG2(CGRect, v, "convertRect:toView:", CGRect, r, id, rt);
	r.origin.y = 0, r.size.height = sl.size.height;
	v = MID(an, "contentView");
orig:
	bot = e ? !entry_anchor(e).top : mkd_st.ploc == MKD_PANEL_LOCATION_BOTTOM;
	if (bot && edge == 1)
		edge = 3;
	((void (*)(id, SEL, CGRect, id, unsigned long))mkd_st.sths[SH_POP].original)(
		s, c, r, v, edge);
	if (e && (pvc = MID(s, "contentViewController")) &&
	    (pv = MID(pvc, "view")) && (pw = MID(pv, "window")) && pw != an &&
	    !mkd_empty_rect((wf = mkd_frame(pw)))) {
		anc = entry_anchor(e),
		pt = mkd_popup_place(&anc, wf.size, zm);
		if (isfinite(pt.x) && isfinite(pt.y))
			MV1(pw, FTL, CGPoint, pt);
		if (MB(pw, "isVisible")) {
			mkd_popup_display(pw);
			close_pops(s);
			close_mods(pw);
			if (DT(e)->rast)
				emit_popup_state(IDV(e), 1);
		}
	}
}
BOOL
v_mpop(id s, SEL c, id it, CGPoint pt, id v)
{
	id e;
	if (mkd_st.inst && v && !MID(v, "window") && (e = v_ent(v)) && DT(e)->svis &&
	    present(e, s))
		return YES;
	return ((BOOL (*)(id, SEL, id, CGPoint, id))mkd_st.sths[SH_MPOP].original)(
		s, c, it, pt, v);
}
id
vstr(id rt, SEL s)
{
	id v = mkd_responds_sel(rt, s) ?
	               ((id (*)(id, SEL))objc_msgSend)(rt, s) :
	               mkd_assoc(rt, s);
	return mkd_kind(v, "NSString") ? v : 0;
}
static void
setact(id e, int act)
{
	struct entry *d = DT(e);
	int on = act != 0;
	if (d->rast && !d->pdr &&
	    (d->btn || !flag_or(mkd_obj_getter(eitem(e), "view"),
	                        MKD_SEL("mkdOwnTrayView"), 0)) &&
	    d->hl != on)
		d->hl = on, d->dirty = YES, schedlay();
}
static void
set_hov(id e, int on)
{
	struct entry *d = DT(e);
	d->hov = on != 0;
	if (!d->hov)
		d->pbtn = 0;
	setact(e, d->hov);
}
void
setpdr(id e, BOOL dr)
{
	struct entry *d = DT(e);
	if (d->pdr == dr)
		return;
	d->pdr = dr;
	if (dr)
		DS(&d->px_s);
	if (mkd_responds(d->root, "mkdPanelDraws:"))
		MV1(d->root, "mkdPanelDraws:", BOOL, dr);
	if (!dr)
		d->dirty = YES, schedlay();
}
int
inband(CGPoint pt)
{
	id ls = mkd_screens();
	unsigned long i, n;
	double bh =
		mkd_st.pht > 0.0 ?
			mkd_st.pht :
			(mkd_st.st_cur_e && !mkd_empty_rect(DT(mkd_st.st_cur_e)->pslot) ?
			         DT(mkd_st.st_cur_e)->pslot.size.height :
			         (mkd_st.cfg ? (double)mkd_surface_config(mkd_st.cfg)
			                          .thickness :
			                0.0));
	int bot = mkd_st.st_cur_e && !mkd_empty_rect(DT(mkd_st.st_cur_e)->pslot) ?
	                  !entry_anchor(mkd_st.st_cur_e).top :
	                  mkd_st.ploc == MKD_PANEL_LOCATION_BOTTOM;
	for (i = 0, n = mkd_count(ls); i < n; i++) {
		id scr = mkd_at(ls, i);
		CGRect f = mkd_frame(scr);
		if (CGRectContainsPoint(f, pt)) {
			int flt = mkd_st.pflt && !mkd_native_fullscreen(
						  mkd_screen_display(scr));
			double b = bh +
			           (flt ? 2 * MKD_PANEL_FLOATING_GAP : 0) + 1;
			return bot ? pt.y <= CGRectGetMinY(f) + b :
			             pt.y >= CGRectGetMaxY(f) - b;
		}
	}
	return 0;
}
static void
dgl_cleanup(int *en)
{
	if (*en)
		dispatch_group_leave(mkd_calls());
}
static void
st_sess_present(const void *target, void *ctx)
{
	const struct st_pop_target *t = target;
	struct mkd_popup_anchor anc;
	if ((void)ctx, t && t->entry && t->menu && mkd_has(mkd_st.ents, t->entry) &&
	                       DT(t->entry)->rast)
		anc = entry_anchor(t->entry),
		mkd_popup_menu_present_anchored(t->menu, &anc);
}
static id
st_sess_menu(const void *target, void *ctx)
{
	return (void)ctx,
	       target ? ((const struct st_pop_target *)target)->menu : 0;
}
static int
st_sess_owns(id m, void *ctx)
{
	for ((void)ctx; m && mkd_st.st_cur_m; m = MID(m, "supermenu"))
		if (m == mkd_st.st_cur_m)
			return 1;
	return 0;
}
static unsigned long
input_btn(unsigned long t, long b)
{
	return t == LD || t == LU || t == LGR ? 0UL :
	       t == RD || t == RU || t == RGR ? 1UL :
	       b > 0                          ? (unsigned long)b :
	                                        0UL;
}
static unsigned long
btn_ev_type(unsigned long btn, int up)
{
	return btn == 0UL ? (up ? LU : LD) :
	       btn == 1UL ? (up ? RU : RD) :
	                    (up ? OU : OD);
}
void
clear_st_replay(void)
{
	mkd_assign((&mkd_st.st_replay.entry), 0),
		memset(&mkd_st.st_replay, 0, sizeof(mkd_st.st_replay));
}
void
clear_st_replayed(void)
{
	objc_storeWeak(&mkd_st.st_replayed.entry, 0);
	memset(&mkd_st.st_replayed, 0, sizeof(mkd_st.st_replayed));
}
static void
replay_unwind(int *ok)
{
	if (!*ok)
		clear_st_replay();
}
static void
capture_st_replay(id e, CGPoint pt, unsigned long btn, unsigned long mod_flags,
                  double ts)
{
	struct entry *d;
	clear_st_replay();
	if (!e || !((d = DT(e))->scene ||
	            (d->rast && (!d->btn || MB(d->btn, "isEnabled")))))
		return;
	mkd_assign((&mkd_st.st_replay.entry), e);
	mkd_st.st_replay = (struct st_pop_replay){
		mkd_st.st_replay.entry, pt, btn, mod_flags, ts, mkd_uptime(), 1
	};
	mkd_popup_hold_begin((Class)CLS("NSPopupMenuWindow"));
}
static int
st_replay_dup(id e, const struct mkd_status_input *in)
{
	double now;
	int dn, ht;
	if (!e || !in || !(MASK(in->type) & M_CLK) || !mkd_st.st_replayed.phase)
		return 0;
	now = mkd_uptime();
	if (mkd_st.st_replayed.at <= 0.0 || now - mkd_st.st_replayed.at > 2.0)
		return clear_st_replayed(), 0;
	if (mkd_ar(objc_loadWeakRetained(&mkd_st.st_replayed.entry)) != e)
		return 0;
	dn = (MASK(in->type) & M_DN) != 0;
	if (input_btn(in->type, in->button) != mkd_st.st_replayed.btn)
		return dn ? (clear_st_replayed(), 0) : 0;
	ht = in->time > 0.0 && mkd_st.st_replayed.ts > 0.0;
	if (dn)
		return mkd_st.st_replayed.phase == 1 &&
		                       (ht ? fabs(in->time - mkd_st.st_replayed.ts) <
		                                        0.005 :
		                             now - mkd_st.st_replayed.at < 0.25) ?
		               (mkd_st.st_replayed.phase = 2, 1) :
		               (clear_st_replayed(), 0);
	return (ht ? in->time >= mkd_st.st_replayed.ts - 0.005 &&
	                        in->time <= mkd_st.st_replayed.ts + 0.5 :
	             now - mkd_st.st_replayed.at < 0.5) ?
	               (clear_st_replayed(), 1) :
	               0;
}
static void
dispatch_st_replay(void)
{
	struct st_pop_replay r;
	unsigned long ig;
	if (!mkd_st.st_replay.pending)
		return;
	r = mkd_st.st_replay, memset(&mkd_st.st_replay, 0, sizeof(mkd_st.st_replay)), ig = mkd_st.gen,
	dispatch_group_enter(mkd_calls());
	dispatch_async(dispatch_get_main_queue(), ^{
	  id e = r.entry;
	  struct entry *d;
	  double now = mkd_uptime();
	  int handled = e && mkd_ar(objc_loadWeakRetained(&mkd_st.st_in_e)) == e &&
		        mkd_st.st_in_btn == r.btn && mkd_st.st_in_at >= r.captured_at &&
		        (r.ts <= 0.0 || mkd_st.st_in_ts <= 0.0 ||
		         fabs(mkd_st.st_in_ts - r.ts) < 0.005);
	  if (!handled && mkd_st.inst && ig == mkd_st.gen &&
	      !mkd_popup_session_active(&mkd_st.st_sess) && e && mkd_has(mkd_st.ents, e) &&
	      (d = DT(e))->svis && r.captured_at > 0.0 &&
	      now - r.captured_at < 1.0) {
		  objc_storeWeak(&mkd_st.st_replayed.entry, e);
		  mkd_st.st_replayed.btn = r.btn, mkd_st.st_replayed.ts = r.ts,
		  mkd_st.st_replayed.at = now, mkd_st.st_replayed.phase = 1;
		  if (d->scene) {
			  prsc(e, r.btn == 1UL, r.ts);
		  } else if (d->rast) {
			  struct mkd_status_input in = {
				  .identity = IDV(e),
				  .type = btn_ev_type(r.btn, 0),
				  .point = CGPointMake(
					  r.pt.x - d->pslot.origin.x,
					  r.pt.y - d->pslot.origin.y),
				  .time = now,
				  .clicks = 1,
				  .button = (long)r.btn,
				  .flags = r.mods,
				  .hasflags = 1,
			  };
			  deliv(e, in);
			  if (mkd_st.inst && ig == mkd_st.gen &&
			      !mkd_popup_session_active(&mkd_st.st_sess) &&
			      mkd_popup_session_closed_at(&mkd_st.st_sess) < now &&
			      mkd_has(mkd_st.ents, e) && (d = DT(e))->svis &&
			      !d->open)
				  in.type = btn_ev_type(r.btn, 1),
				  in.time = mkd_uptime(), deliv(e, in);
		  }
	  }
	  mkd_rel(e), dispatch_group_leave(mkd_calls());
	});
}
static int
st_sess_hit(CGPoint pt, int down, unsigned long btn, double ts, void *next_out,
            void *ctx)
{
	unsigned long i, n, mod_flags;
	double opened;
	(void)ctx;
	if (down <= 0)
		return MKD_POPUP_HIT_PASS;
	opened = mkd_popup_session_opened_at(&mkd_st.st_sess);
	if (ts > 0.0 && ts < opened && opened - ts < 2.0)
		return MKD_POPUP_HIT_CONSUME;
	mod_flags = MSG(unsigned long, CLS("NSEvent"), "modifierFlags");
	for (i = 0, n = mkd_count(mkd_st.ents); i < n; i++) {
		id oe = mkd_at(mkd_st.ents, i), om;
		struct entry *od = DT(oe);
		if (!od->svis || !CGRectContainsPoint(od->pslot, pt))
			continue;
		if (oe == mkd_st.st_cur_e)
			return clear_st_replay(), MKD_POPUP_HIT_CANCEL;
		if ((btn == 0UL || btn == 1UL) && od->rast &&
		    (!od->btn || MB(od->btn, "isEnabled")) &&
		    (om = MID(eitem(oe), "menu"))) {
			struct st_pop_target *nx = next_out;
			clear_st_replay(), mkd_assign((&mkd_st.st_pend_e), oe),
				mkd_assign((&mkd_st.st_pend_m), om);
			*nx = (struct st_pop_target){ oe, om };
			return MKD_POPUP_HIT_SWITCH;
		}
		capture_st_replay(oe, pt, btn, mod_flags, ts);
		return MKD_POPUP_HIT_CANCEL;
	}
	clear_st_replay();
	if (!inband(pt))
		return MKD_POPUP_HIT_PASS;
	mkd_popup_hold_begin((Class)CLS("NSPopupMenuWindow"));
	return MKD_POPUP_HIT_CANCEL_REPOST;
}
static void
st_menu_shown(id window)
{
	double opened = mkd_popup_session_opened_at(&mkd_st.st_sess);

	/* AppKit sets visibility inside its order operation. A cold menu can
	 * still be off screen until that call returns to the tracking loop. */
	if (window)
		CFRetain(window);
	rl_run(^{
	  id e = mkd_st.st_cur_e;

	  if (mkd_st.inst && e && mkd_has(mkd_st.ents, e) &&
	      opened == mkd_popup_session_opened_at(&mkd_st.st_sess)) {
		  close_pops(nil);
		  close_mods(window);
		  emit_popup_state(IDV(e), 1);
	  }
	  mkd_rel(window);
	});
}
static void
st_sess_state(int open, const void *target, void *ctx)
{
	const struct st_pop_target *t = target;
	id e = t ? t->entry : 0;
	uint64_t idv = e ? IDV(e) : 0;
	struct entry *d;
	(void)ctx;
	if (open) {
		mkd_assign((&mkd_st.st_cur_e), e),
			mkd_assign((&mkd_st.st_cur_m), (t ? t->menu : 0)),
			mkd_assign((&mkd_st.st_pend_e), 0),
			mkd_assign((&mkd_st.st_pend_m), 0);
		if (e && mkd_has(mkd_st.ents, e)) {
			DT(e)->open = YES;
			if (!mkd_popup_on_show((Class)CLS("NSPopupMenuWindow"),
			                       st_menu_shown))
				st_menu_shown(nil);
		}
		return;
	}
	mkd_popup_on_show(Nil, NULL);
	if (e)
		objc_storeWeak(&mkd_st.st_closed_e, e);
	if (e && mkd_has(mkd_st.ents, e))
		d = DT(e), d->open = d->popc > 0,
		d->hov = d->svis &&
		         CGRectContainsPoint(d->pslot,
		                             MSG(CGPoint, CLS("NSEvent"),
		                                 "mouseLocation")),
		setact(e, d->hov);
	mkd_assign((&mkd_st.st_cur_e), 0), mkd_assign((&mkd_st.st_cur_m), 0);
	if (!mkd_popup_session_active(&mkd_st.st_sess)) {
		mkd_assign((&mkd_st.st_pend_e), 0), mkd_assign((&mkd_st.st_pend_m), 0);
		if (!e)
			return;
		if (mkd_st.inst && !mkd_st.held_menus &&
		    (mkd_st.st_replay.pending || mkd_st.st_sess.has_repost) &&
		    mkd_popup_hold_status().count && tray_switch_timer()) {
			mkd_st.held_menus = mkd_popup_hold_take();
			mkd_st.held_item = idv;
		} else {
			emit_popup_state(idv, 0);
		}
	}
}
static void
st_sess_repost(CGPoint pt, unsigned long btn, unsigned long mod_flags,
               double ts, void *ctx)
{
	id bd, msg;
	(void)ctx;
	if (!mkd_st.inst)
		return;
	bd = mkd_dict();
	mkd_put(bd, "pid", mkd_integer(getpid())),
		mkd_put(bd, "kind", STR("click")),
		mkd_put(bd, "from", STR("tray")),
		mkd_put(bd, "x", mkd_number(pt.x)),
		mkd_put(bd, "y", mkd_number(pt.y)),
		mkd_put(bd, "btn", mkd_u64(btn)),
		mkd_put(bd, "mods", mkd_u64(mod_flags)),
		mkd_put(bd, "ts", mkd_number(ts));
	if ((msg = mkd_remote_encode(bd)))
		send_popup_msg(msg, 0, 1);
}
static const struct mkd_popup_session_ops st_sess_ops = {
	st_sess_present, st_sess_menu, st_sess_hit,   NULL,
	st_sess_state,   st_sess_owns, st_sess_repost
};
static int
present_at(id e, id pop, double ts)
{
	struct entry *d = DT(e);
	id m = pop ? pop : MID(eitem(e), "menu");
	struct st_pop_target tgt;
	double t0;
	if (!m || !d->rast)
		return 0;
	if (mkd_popup_session_active(&mkd_st.st_sess)) {
		t0 = mkd_popup_session_opened_at(&mkd_st.st_sess);
		if (ts > 0.0 && ts < t0 && t0 - ts < 2.0)
			return 1;
		clear_st_replay();
		if (mkd_st.st_cur_e == e && mkd_st.st_cur_m == m &&
		    !mkd_popup_session_has_pending(&mkd_st.st_sess)) {
			mkd_popup_session_cancel(&mkd_st.st_sess, 1);
			return 1;
		}
		mkd_assign((&mkd_st.st_pend_e), e);
		mkd_assign((&mkd_st.st_pend_m), m);
		tgt = (struct st_pop_target){ e, m };
		mkd_popup_session_open(&mkd_st.st_sess, &tgt);
		return 1;
	}
	t0 = mkd_popup_session_closed_at(&mkd_st.st_sess);
	if (ts > 0.0 && ts <= t0 && t0 - ts < 2.0 &&
	    mkd_ar(objc_loadWeakRetained(&mkd_st.st_closed_e)) == e)
		return 1;
	clear_st_replay();
	mkd_status_compact_cancel();
	if (!mkd_st.st_sess.ops)
		mkd_popup_session_init(&mkd_st.st_sess, &st_sess_ops, sizeof(tgt),
		                        NULL);
	{
		id he __attribute__((cleanup(mkd_releasing))) =
			(id)CFRetain(e);
		id hm __attribute__((cleanup(mkd_releasing))) =
			(id)CFRetain(m);
		int dg __attribute__((cleanup(dgl_cleanup))) = 1;
		int ok __attribute__((cleanup(replay_unwind))) = 0;
		(void)he, (void)hm, (void)dg,
			dispatch_group_enter(mkd_calls());
		tgt = (struct st_pop_target){ e, m };
		mkd_popup_session_open(&mkd_st.st_sess, &tgt);
		ok = 1;
	}
	dispatch_st_replay();
	return 1;
}
static Class
pbase(id o)
{
	Class t;
	for (t = object_getClass(o); t; t = class_getSuperclass(t))
		if (mkd_has(mkd_st.prxs, (id)t))
			return class_getSuperclass(t);
	return object_getClass(o);
}
static BOOL
sopen(id e, BOOL on)
{
	if (!e)
		return on;
	DT(e)->open = on || DT(e)->popc > 0;
	return NO;
}
static void
pact(id s, SEL c, id a)
{
	id e = eby(EB_BTN, s, 0);
	if (!e || !present(e, 0))
		((void (*)(id, SEL, id))class_getMethodImplementation(
			pbase(s), c))(s, c, a);
}
static Class
pcls(id s, SEL c)
{
	(void)c;
	return pbase(s);
}
static void
phl(id s, SEL c, BOOL on)
{
	on = sopen(eby(EB_BTN, s, 0), on);
	((void (*)(id, SEL, BOOL))class_getMethodImplementation(pbase(s), c))(
		s, c, on);
}
static void
pchl(id s, SEL c, BOOL on, CGRect f, id v)
{
	on = sopen(eby(EB_BTN, v, 0), on);
	((void (*)(id, SEL, BOOL, CGRect, id))class_getMethodImplementation(
		pbase(s), c))(s, c, on, f, v);
}
#define PSEND(f, mode)                                                        \
        static long f(id s, SEL c, unsigned long long m)                      \
        {                                                                     \
                id e = eby((mode), s, 0);                                     \
                long r = ((sa_fn)class_getMethodImplementation(pbase(s), c))( \
                        s, c, m);                                             \
                return e ? (DT(e)->amask = m, DT(e)->has_amask = 1, r) : r;   \
        }
PSEND(psendact, EB_BTN)
PSEND(pcsendact, EB_CELL)
int
is_kvo_class(id o)
{
	Class c = o ? object_getClass(o) : Nil;

	return c && c != MSG(Class, o, "class") &&
	       !strncmp(class_getName(c), "NSKVONotifying_", 15);
}
Class
mkproxy(Class t, int cell)
{
	static const struct mkd_method_desc bsp[] = {
		{ "mouseDown:", (IMP)pact, "v24@0:8@16" },
		{ "rightMouseDown:", (IMP)pact, "v24@0:8@16" },
		{ "performClick:", (IMP)pact, "v24@0:8@16" },
		{ "class", (IMP)pcls, "#16@0:8" },
		{ "highlight:", (IMP)phl, "v20@0:8B16" },
		{ "setHighlighted:", (IMP)phl, "v20@0:8B16" },
		{ "sendActionOn:", (IMP)psendact, NULL },
	};
	static const struct mkd_method_desc csp[] = {
		{ "highlight:withFrame:inView:", (IMP)pchl, NULL },
		{ "class", (IMP)pcls, "#16@0:8" },
		{ "sendActionOn:", (IMP)pcsendact, NULL },
	};
	char nm[256];
	Class p;
	if (!t || !strncmp(class_getName(t), "NSKVONotifying_", 15))
		return Nil;
	if (cell &&
	    !class_getInstanceMethod(
		    t, MKD_SEL("highlight:withFrame:inView:")))
		return Nil;
	snprintf(nm, sizeof(nm), "%s_%s", mkd_status_class_name(), class_getName(t));
	p = mkd_define_class(class_getName(t), nm, 0, cell ? csp : bsp,
	                      cell ? LEN(csp) : LEN(bsp), NULL);
	return p && class_getSuperclass(p) == t ? (mkd_add(mkd_st.prxs, (id)p), p) :
	                                          Nil;
}
void
ibg(id s, SEL c, CGRect r, BOOL hl)
{
	id e;
	if (mkd_st.inst && (e = eby(EB_IT, s, 0)))
		hl = DT(e)->open != hl ? sopen(e, hl) : NO;
	((void (*)(id, SEL, CGRect, BOOL))mkd_st.sths[SH_BG].original)(s, c, r, hl);
}
id
natitem(id w, id *btn, int rep)
{
	Class rc = (Class)CLS("NSStatusBarContentView"),
	      bc = (Class)CLS("NSStatusBarButton");
	id rt = MID(w, "contentView"), wr, cd, it;
	if (!rc || !bc || !rt || object_getClass(rt) != rc ||
	    mkd_count(MID(rt, "subviews")) != 1)
		return 0;
	wr = MID(MID(rt, "subviews"), "firstObject");
	if (object_getClass(wr) != (Class)CLS("NSView") ||
	    mkd_count(MID(wr, "subviews")) != 1)
		return 0;
	cd = MID(MID(wr, "subviews"), "firstObject");
	if (rep && IS(cd, bc) && mkd_has(mkd_st.prxs, (id)object_getClass(cd)))
		object_setClass(cd, class_getSuperclass(object_getClass(cd)));
	if (!IS(cd, bc) || (object_getClass(cd) != MSG(Class, cd, "class") &&
	                    !is_kvo_class(cd)))
		return 0;
	it = mkd_obj_getter(cd, "_statusItem");
	if (!mkd_kind(it, "NSStatusItem"))
		it = mkd_obj_getter(w, "statusItem");
	return mkd_kind(it, "NSStatusItem") && MID(it, "button") == cd &&
	                       !MID(it, "view") ?
	               (*btn = cd, it) :
	               0;
}
id
custitem(id w)
{
	Class rc = (Class)CLS("NSStatusBarContentView");
	id rt = MID(w, "contentView"), it = mkd_obj_getter(w, "statusItem"),
	   c;
	if (!mkd_kind(it, "NSStatusItem") || !rc ||
	    (mkd_visible(it) && (!rt || object_getClass(rt) != rc)))
		return 0;
	c = MID(it, "view");
	return c && c != rt &&
	                       ((rt &&
	                         MSG1(BOOL, c, "isDescendantOf:", id, rt)) ||
	                        (!mkd_visible(it) &&
	                         (!MID(c, "window") ||
	                          MID(c, "window") == w))) ?
	               it :
	               0;
}
void
expopen(id e, BOOL open)
{
	struct entry *d = e ? DT(e) : NULL;
	if (d && d->ap && EQ(d->ap, "controlcenter") && d->open != open)
		d->open = open, schedlay();
}
void
popmenu(id s, SEL c, id m)
{
	id e;
	if (mkd_st.inst && m && (e = eby(EB_IT, s, 0)) && DT(e)->svis &&
	    present(e, m))
		return;
	((void (*)(id, SEL, id))mkd_st.sths[SH_IPOP].original)(s, c, m);
}
void
aplay(id obj)
{
	id ps;
	unsigned long n;
	CGFloat nr, ny, nh;
	if (!mkd_kind(obj, "NSString"))
		return;
	ps = MSG1(id, obj, "componentsSeparatedByString:", id, STR(" "));
	n = mkd_count(ps);
	if (!mkd_st.inst || (n != 5 && n != 7) ||
	    MSG(int, mkd_at(ps, 0), "intValue") != getpid())
		return;
	nr = mkd_double(mkd_at(ps, 1));
	ny = mkd_double(mkd_at(ps, 2));
	nh = mkd_double(mkd_at(ps, 3));
	if (mkd_st.pright == nr && mkd_st.py_ == ny && mkd_st.pht == nh &&
	    mkd_st.psurfs)
		return;
	mkd_st.pright = nr;
	mkd_st.py_ = ny;
	mkd_st.pht = nh;
	schedlay();
}
static int
btn_has_gestures(id btn)
{
	id grs = btn && mkd_responds(btn, "gestureRecognizers") ?
	                 MID(btn, "gestureRecognizers") :
	                 nil;
	unsigned long i, n = mkd_count(grs);

	for (i = 0; i < n; i++)
		if (MB(mkd_at(grs, i), "isEnabled"))
			return 1;
	return 0;
}
static id
gh_hit(id s, SEL c)
{
	(void)s;
	(void)c;
	return mkd_st.ghit;
}
static id
gh_hit_ev(id s, SEL c, id ev)
{
	(void)s;
	(void)c;
	(void)ev;
	return mkd_st.ghit;
}
static void
gh_dealloc(id s, SEL c)
{
	MSUPER(void, s, objc_getClass("NSObject"), c);
	mkd_st.g_live--;
}
static void
btn_send_gestures(id e, id btn, SEL ev_sel, id ev)
{
	static const struct mkd_method_desc gsp[] = {
		{ "_lastLeftHit", (IMP)gh_hit, "@16@0:8" },
		{ "_hitTestForCursorEvent:", (IMP)gh_hit_ev, "@24@0:8@16" },
		{ "dealloc", (IMP)gh_dealloc, "v16@0:8" },
	};
	struct entry *d = DT(e);
	Class ec;
	id grs, cp, prev;
	unsigned long i, n;

	if (!ev_sel || !ev)
		return;
	ec = objc_getClass("_NSGFGestureEnvironment");
	if (!ec)
		ec = objc_getClass("_NSAKGestureEnvironment");
	if (ec) {
		if (!d->ghost) {
			id gh;

			if (mk_cls(&mkd_st.g_cls, "NSObject",
			           "MKDStatusGestureHost", 0, gsp, LEN(gsp),
			           NULL) &&
			    (gh = MID((id)mkd_st.g_cls, "alloc"))) {
				mkd_st.g_live++;
				if ((gh = MID(gh, "init"))) {
					mkd_assign(&d->ghost, gh);
					CFRelease(gh);
				}
			}
		}
		if (!d->genv && d->ghost) {
			id env = MID(MID((id)ec, "alloc"), "init");

			if (env) {
				MV1(env, "setWindow:", id, d->ghost);
				mkd_assign(&d->genv, env);
				CFRelease(env);
			}
		}
		if (d->genv &&
		    mkd_responds(
			    d->genv,
			    "sendEventToGestureRecognizers:requireAcceptsFirstMouse:")) {
			prev = mkd_st.ghit;
			mkd_st.ghit = btn;
			MSG2(id, d->genv,
			     "sendEventToGestureRecognizers:"
			     "requireAcceptsFirstMouse:",
			     id, ev, BOOL, NO);
			mkd_st.ghit = prev;
			return;
		}
	}
	grs = MID(btn, "gestureRecognizers");
	if (!mkd_count(grs))
		return;
	cp = mkd_copy(grs);
	for (i = 0, n = mkd_count(cp); i < n; i++) {
		id gr = mkd_at(cp, i);

		if (!MB(gr, "isEnabled") || !mkd_responds_sel(gr, ev_sel))
			continue;
		MSG1_SEL(void, gr, ev_sel, id, ev);
		if (mkd_responds(gr, "_updateGesture"))
			MV(gr, "_updateGesture");
		if (mkd_responds(gr, "_resetIfFinished"))
			MV(gr, "_resetIfFinished");
	}
	CFRelease(cp);
}
static int
exp_is_candidate(id w)
{
	return w && mkd_st.inst && mkd_st.exp_wins && !mkd_st.exp_in &&
	       !mkd_kind(w, SBW) && !mkd_kind(w, "NSPopupMenuWindow") &&
	       !(mkd_st.a_cls && IS(w, mkd_st.a_cls)) &&
	       !mkd_status_model_context(w) && !mkd_status_scene_window(w);
}
static id
exp_owner(id w)
{
	id e = MSG1(id, mkd_st.exp_wins, "objectForKey:", id, w), it;

	if (ELIVE(e))
		return e;
	e = mkd_ar(objc_loadWeakRetained(&mkd_st.exp_e));
	if (!ELIVE(e))
		return nil;
	it = eitem(e);
	if ((it && mkd_responds(it, "expandedInterfaceSession") &&
	     MID(it, "expandedInterfaceSession") != nil) ||
	    (mkd_st.exp_t > 0.0 && mkd_uptime() - mkd_st.exp_t < 1.0)) {
		mkd_set(mkd_st.exp_wins, w, e);
		return e;
	}
	return nil;
}
static CGSize
exp_fit_size(const struct mkd_popup_anchor *anc, CGSize sz)
{
	double sp, avail;

	if (!anc || mkd_empty_rect(anc->screen) || !isfinite(anc->edge))
		return sz;
	sp = popup_spacing_clamp(anc->spacing);
	avail = (anc->top ? anc->edge - anc->screen.origin.y :
	                    CGRectGetMaxY(anc->screen) - anc->edge) -
	        2.0 * sp;
	if (isfinite(avail) && avail >= 100.0 && sz.height > avail)
		sz.height = floor(avail);
	return sz;
}
static CGPoint
exp_place_pt(id w, id e, CGSize sz)
{
	struct mkd_popup_anchor anc = entry_anchor(e);
	struct PopupMargin m;
	int laid = 0;

	mkd_st.exp_in++;
	m = mkd_popup_content(w, &laid);
	mkd_st.exp_in--;
	if (!laid)
		m = (struct PopupMargin){ 0, 0, 0, 0 };
	return mkd_popup_place(&anc, sz, m);
}
static void
exp_place_window(id w, id e, BOOL disp, int force)
{
	struct mkd_popup_anchor anc = entry_anchor(e);
	CGRect f = mkd_frame(w);
	CGSize fit = exp_fit_size(&anc, f.size);
	CGPoint cur = CGPointMake(CGRectGetMinX(f), CGRectGetMaxY(f));
	CGPoint pt = exp_place_pt(w, e, fit);
	IMP nx;

	if (!isfinite(pt.x) || !isfinite(pt.y))
		return;
	if (fabs(fit.height - f.size.height) >= 0.5 &&
	    (nx = mkd_addhook_next(&mkd_st.exphk[EH_FRM],
	                           MKD_SEL("setFrame:display:")))) {
		CGRect nf = CGRectMake(pt.x, pt.y - fit.height, fit.width,
		                       fit.height);

		mkd_st.exp_in++;
		((void (*)(id, SEL, CGRect, BOOL))nx)(
			w, MKD_SEL("setFrame:display:"), nf, disp);
		mkd_st.exp_in--;
		return;
	}
	if (!force && fabs(pt.x - cur.x) < 0.5 && fabs(pt.y - cur.y) < 0.5)
		return;
	if ((nx = mkd_addhook_next(&mkd_st.exphk[EH_TL], MKD_SEL(FTL)))) {
		mkd_st.exp_in++;
		((void (*)(id, SEL, CGPoint))nx)(w, MKD_SEL(FTL), pt);
		mkd_st.exp_in--;
	}
}
static void
exp_repin(id w)
{
	id e = w && mkd_st.exp_wins ?
	               MSG1(id, mkd_st.exp_wins, "objectForKey:", id, w) :
	               nil;

	if (!ELIVE(e) || !MB(w, "isVisible") || mkd_st.exp_in)
		return;
	exp_place_window(w, e, YES, 0);
}
static CGRect
exp_reframe(id s, CGRect f)
{
	struct mkd_popup_anchor anc;
	id e;
	CGPoint pt;

	if (!exp_is_candidate(s) || !(e = exp_owner(s)))
		return f;
	anc = entry_anchor(e);
	f.size = exp_fit_size(&anc, f.size);
	pt = exp_place_pt(s, e, f.size);
	if (isfinite(pt.x) && isfinite(pt.y))
		f.origin = CGPointMake(pt.x, pt.y - f.size.height);
	return f;
}
static void
exp_tl(id s, SEL c, CGPoint pt)
{
	IMP nx = mkd_addhook_next(&mkd_st.exphk[EH_TL], c);
	id e;

	if (exp_is_candidate(s) && (e = exp_owner(s))) {
		CGPoint np = exp_place_pt(s, e, mkd_frame(s).size);

		if (isfinite(np.x) && isfinite(np.y))
			pt = np;
	}
	mkd_st.exp_in++;
	((void (*)(id, SEL, CGPoint))nx)(s, c, pt);
	mkd_st.exp_in--;
}
static void
exp_org(id s, SEL c, CGPoint o)
{
	IMP nx = mkd_addhook_next(&mkd_st.exphk[EH_ORG], c);
	CGRect f = mkd_frame(s);

	f.origin = o;
	f = exp_reframe(s, f);
	mkd_st.exp_in++;
	((void (*)(id, SEL, CGPoint))nx)(s, c, f.origin);
	mkd_st.exp_in--;
}
static void
exp_frm(id s, SEL c, CGRect f, BOOL disp)
{
	IMP nx = mkd_addhook_next(&mkd_st.exphk[EH_FRM], c);

	f = exp_reframe(s, f);
	mkd_st.exp_in++;
	((void (*)(id, SEL, CGRect, BOOL))nx)(s, c, f, disp);
	mkd_st.exp_in--;
}
static void
exp_anm(id s, SEL c, CGRect f, BOOL disp, BOOL anm)
{
	IMP nx = mkd_addhook_next(&mkd_st.exphk[EH_ANM], c);

	f = exp_reframe(s, f);
	mkd_st.exp_in++;
	((void (*)(id, SEL, CGRect, BOOL, BOOL))nx)(s, c, f, disp, anm);
	mkd_st.exp_in--;
}
static void
exp_ord(id s, SEL c, long place, long other)
{
	IMP nx = mkd_addhook_next(&mkd_st.exphk[EH_ORD], c);
	id e = nil;

	if (!exp_is_candidate(s)) {
		((void (*)(id, SEL, long, long))nx)(s, c, place, other);
		return;
	}
	if (place == 0) {
		((void (*)(id, SEL, long, long))nx)(s, c, place, other);
		if (MSG1(id, mkd_st.exp_wins, "objectForKey:", id, s)) {
			mod_pop_close(s, 1);
			mkd_del(mkd_st.exp_wins, s);
		}
		return;
	}
	if ((e = exp_owner(s)))
		exp_place_window(s, e, NO, 1);
	((void (*)(id, SEL, long, long))nx)(s, c, place, other);
	if (e && MB(s, "isVisible")) {
		exp_repin(s);
		mkd_popup_display(s);
		close_pops(nil);
		if (!mkd_assoc(s, &mkd_st.popkey)) {
			mkd_setassoc(s, &mkd_st.popkey, mkd_u64(IDV(e)));
			emit_popup_state(IDV(e), 1);
		}
	}
}
static const struct addhook_desc exp_desc[EH_CNT] = {
	{ FTL, "v32@0:8{CGPoint=dd}16", (IMP)exp_tl },
	{ "orderWindow:relativeTo:", "v32@0:8q16q24", (IMP)exp_ord },
	{ "setFrame:display:", "v52@0:8" DRECT "16B48", (IMP)exp_frm },
	{ "setFrame:display:animate:", "v56@0:8" DRECT "16B48B52",
	  (IMP)exp_anm },
	{ "setFrameOrigin:", "v32@0:8{CGPoint=dd}16", (IMP)exp_org },
};
static void
exp_ensure_hooks(void)
{
	Class pc;

	if (mkd_st.exp_wins || !mkd_st.inst)
		return;
	pc = objc_getClass("NSPanel");
	if (pc && addhooks_op(mkd_st.exphk, pc, exp_desc, EH_CNT, 0)) {
		mkd_assign(&mkd_st.exp_wins,
		           MC("NSMapTable", "weakToWeakObjectsMapTable"));
		gmon_install();
	}
}
static void
exp_toggle(id e, id it, double ts)
{
	id sess;

	if (!mkd_status_item_has_expanded(it))
		return;
	exp_ensure_hooks();
	sess = mkd_responds(it, "expandedInterfaceSession") ?
	               MID(it, "expandedInterfaceSession") :
	               nil;
	if (sess) {
		if (mkd_responds(it, "_endExpandedInterfaceSession:animate:"))
			MV2(it, "_endExpandedInterfaceSession:animate:", BOOL,
			    YES, BOOL, NO);
		return;
	}
	objc_storeWeak(&mkd_st.exp_e, e);
	mkd_st.exp_t = mkd_st.ptime = mkd_uptime();
	mkd_st.pclick_ts = ts;
	if (mkd_responds(it, "_beginExpandedInterfaceSession:"))
		MV1(it, "_beginExpandedInterfaceSession:", double,
		    ts > 0.0 ? ts : mkd_uptime());
}
void
close_exp(void)
{
	id cp, e, it;
	unsigned long i, n;

	if (!mkd_st.ents)
		return;
	for (cp = mkd_copy(mkd_st.ents), i = 0, n = mkd_count(cp); i < n;
	     i++) {
		e = mkd_at(cp, i);
		it = eitem(e);
		if (mkd_status_item_has_expanded(it) &&
		    mkd_responds(it, "expandedInterfaceSession") &&
		    MID(it, "expandedInterfaceSession") != nil &&
		    mkd_responds(it, "_endExpandedInterfaceSession:animate:"))
			MV2(it, "_endExpandedInterfaceSession:animate:", BOOL,
			    YES, BOOL, NO);
	}
	CFRelease(cp);
}
void
exp_unhook_all(int fin)
{
	id ks;
	unsigned long i, n;

	if (mkd_st.exp_wins) {
		for (ks = mkd_map_keys(mkd_st.exp_wins), i = 0,
		    n = mkd_count(ks);
		     i < n; i++)
			mod_pop_close(mkd_at(ks, i), !fin);
	}
	objc_storeWeak(&mkd_st.exp_e, 0);
	mkd_st.exp_t = 0.0;
	mkd_assign(&mkd_st.exp_wins, 0);
	addhooks_op(mkd_st.exphk, Nil, exp_desc, EH_CNT, fin);
}
static void
dropin(unsigned **p)
{
	--**p;
}
static void
deliv(id e, struct mkd_status_input in)
{
	struct entry *d = DT(e);
	id rt = d->root, vw, ev, pv;
	double x = in.point.x - d->dorg.x, y = in.point.y - d->dorg.y;
	long w = ewinnum(e);
	unsigned long long mt = MASK(in.type);
	SEL ev_sel = mkd_status_event_sel(in.type);
	CGRect bnd;
	CGSize cell = ECELL(d);
	if (!isfinite(x) || !isfinite(y))
		return;
	if (!(in.flags & (1UL << 20)) && cell.width > 0 && cell.height > 0 &&
	    CGRectContainsPoint((CGRect){ CGPointZero, cell }, in.point) &&
	    (in.type <= RGR || in.type >= OD)) {
		bnd = mkd_bounds(rt);
		if (bnd.size.width > 1)
			x = fmin(fmax(x, CGRectGetMinX(bnd)),
			         CGRectGetMaxX(bnd) - 1);
		if (bnd.size.height > 1)
			y = fmin(fmax(y, CGRectGetMinY(bnd) + 1),
			         CGRectGetMaxY(bnd));
	}
	vw = mkd_status_model_hit(rt, x, y);
	if (!mkd_status_model_input(rt, &x, &y))
		return;
	in.point = CGPointMake(x, y);
	if (mkd_status_navigate(rt, in.type, in.keycode, in.flags, w,
	                        ^(id v) {
				  setcev(v);
				}) ||
	    !(ev = mkd_status_make_event(w, &in)))
		return;
	if (mt & M_DN) {
		objc_storeWeak(&mkd_st.pentry, e);
		mod_sw_arm(e);
	}
	if ((pv = MID(NSApp, "currentEvent")))
		CFRetain(pv);
	setcev(ev);
	if ((mt & M_LR) && present_at(e, 0, in.time))
		goto done;
	if (d->btn &&
	    (mt & (M_LR | MASK(LU) | MASK(RU) | MASK(LGR) | MASK(RGR) |
	           MASK(OD) | MASK(OU) | MASK(OGR) | M_EE))) {
		id btn = d->btn;
		if (mt & M_EE) {
			set_hov(e, in.type == ENT);
		} else if (MB(btn, "isEnabled")) {
			SEL act = MSG(SEL, btn, "action");
			id it = eitem(e);

			if (!act && btn_has_gestures(btn)) {
				btn_send_gestures(e, btn, ev_sel, ev);
			} else if (!act && (mt & MASK(LD)) &&
			           mkd_status_item_has_expanded(it)) {
				exp_toggle(e, it, in.time);
			} else if (mt & (M_LR | MASK(LU) | MASK(RU))) {
				uint8_t wh =
					(mt & (MASK(LD) | MASK(LU))) ? 1 : 2;
				if (!d->has_amask) {
					SEL s_act = MKD_SEL("sendActionOn:");
					sa_fn fn = (sa_fn)
						class_getMethodImplementation(
							pbase(btn), s_act);
					d->amask = (unsigned long long)fn(
						btn, s_act, MASK(LU));
					fn(btn, s_act, d->amask);
					d->has_amask = 1;
				}
				if (mt & M_LR)
					d->pbtn = wh;
				else if (d->pbtn == wh)
					d->pbtn = 0;
				else
					goto done;
				if (d->amask & mt)
					MSG2(BOOL, btn, "sendAction:to:", SEL,
					     act, id, MID(btn, "target"));
			}
		}
	} else if (mkd_st.idepth > 0 && !d->btn && (mt & M_UP)) {
		MV2(NSApp, "postEvent:atStart:", id, ev, BOOL, NO);
	} else {
		if (mt & M_EE)
			set_hov(e, in.type == ENT);
		if (mt & M_DN) {
			unsigned *p __attribute__((cleanup(dropin))) = &mkd_st.idepth;
			++mkd_st.idepth;
			MSG1_SEL(void, vw, ev_sel, id, ev);
		} else {
			MSG1_SEL(void, mt &M_EE ? rt : vw, ev_sel, id, ev);
		}
	}
done:
	setcev(pv);
	mkd_rel(pv);
}
static void
repin_map(id map, id e, void (*fn)(id))
{
	id ks, w;
	unsigned long i, n;

	if (!map)
		return;
	ks = mkd_map_keys(map);
	for (i = 0, n = mkd_count(ks); i < n; i++)
		if (MSG1(id, map, "objectForKey:", id, (w = mkd_at(ks, i))) ==
		    e)
			fn(w);
}
void
aslay(id frs)
{
	id cp, e, fr, cv;
	struct entry *d;
	struct mkd_popup_layout pl;
	unsigned long i, nc, k, nf = mkd_count(frs);
	uint64_t wid, wbuf[64], *wids = wbuf;
	CGFloat sc;
	CGSize cell;
	int changed, any_changed = 0;
	if (!mkd_st.inst)
		return;
	if (nf > LEN(wbuf))
		wids = malloc(nf * sizeof(*wids));
	if (wids)
		for (k = 0; k < nf; k++)
			wids[k] = mkd_u64v(mkd_get(mkd_at(frs, k), "window"));
	for (cp = mkd_copy(mkd_st.ents), i = 0, nc = mkd_count(cp); i < nc;
	     i++) {
		BOOL was_vis;
		e = mkd_at(cp, i);
		d = DT(e);
		wid = IDV(e);
		was_vis = d->svis;
		d->svis = NO;
		changed = 0;
		for (fr = 0, k = 0; k < nf && !fr; k++) {
			uint64_t fw = wids ? wids[k] :
			                     mkd_u64v(mkd_get(mkd_at(frs, k),
			                                      "window"));
			if (fw == wid)
				fr = mkd_at(frs, k);
		}
		if (fr) {
			sc = mkd_double(mkd_get(fr, "scale"));
			cv = mkd_get(fr, "cell");
			if (POS(sc) && sc != d->ssc) {
				d->ssc = sc;
				d->dirty = YES;
			}
			cell = mkd_kind(cv, "NSString") ?
			               NSSizeFromString(cv) :
			               CGSizeZero;
			if (POS(cell.width) && POS(cell.height) &&
			    !CGSizeEqualToSize(cell, d->cell)) {
				d->cell = cell;
				d->dirty = YES;
			}
			d->pbd = d->rast;
			d->svis = mkd_flag(mkd_get(fr, "visible"));
			mkd_popup_layout_decode(fr, &pl);
			if ((isnan(pl.edge) != isnan(d->pedge)) ||
			    (!isnan(pl.edge) &&
			     fabs(pl.edge - d->pedge) > 0.5) ||
			    fabs(pl.spacing - d->psp) > 0.5)
				changed = 1;
			d->pedge = pl.edge;
			d->psp = pl.spacing;
			if (pl.has_frame && !mkd_empty_rect(pl.frame)) {
				if (!CGRectEqualToRect(pl.frame, d->pslot))
					changed = 1;
				d->pslot = pl.frame;
				if (d->svis && (d->lc || d->ret))
					mkd_status_lifecycle_place(eitem(e),
					                           pl.frame);
				if (d->svis && d->rast && !d->scene && !d->pdr)
					vslot(d->root, dslot(e), NULL);
			} else if (!mkd_empty_rect(d->pslot)) {
				d->pslot = CGRectZero;
				changed = 1;
			}
			if (pl.has_tray_frame &&
			    !mkd_empty_rect(pl.tray_frame)) {
				if (!CGRectEqualToRect(pl.tray_frame,
				                       d->tray_frame))
					changed = 1;
				d->tray_frame = pl.tray_frame;
			} else if (!mkd_empty_rect(d->tray_frame)) {
				d->tray_frame = CGRectZero;
				changed = 1;
			}
			if (changed) {
				repin_map(mkd_st.mods, e, mod_repin);
				repin_map(mkd_st.exp_wins, e, exp_repin);
			}
			if (!d->scene)
				setpdr(e, mkd_flag(mkd_get(fr, "drawn")));
		} else {
			if (!mkd_empty_rect(d->pslot)) {
				d->pslot = CGRectZero;
				changed = 1;
			}
			if (!mkd_empty_rect(d->tray_frame)) {
				d->tray_frame = CGRectZero;
				changed = 1;
			}
		}
		if (d->svis != was_vis)
			changed = 1;
		if (changed)
			any_changed = 1;
		if (!d->svis) {
			d->pbtn = 0;
			d->hov = NO;
			clear_pentry(e);
			setact(e, 0);
		}
		if (!d->scene)
			mkd_status_model_show(d->root, d->svis);
		if (d->dirty)
			schedlay();
	}
	CFRelease(cp);
	if (wids && wids != wbuf)
		free(wids);
	if (any_changed)
		mkd_status_banner_publish_slots();
}
void
rstpx(int unb)
{
	unsigned long i, n;
	for (i = 0, n = mkd_count(mkd_st.ents); i < n; i++) {
		struct entry *d = DT(mkd_at(mkd_st.ents, i));
		if (!d->rast)
			continue;
		DS(&d->px_s);
		DS(&d->rel_s);
		d->dirty = YES;
		if (unb)
			d->pbd = NO;
	}
}
static int
prsc(id e, int sec, double ts)
{
	struct entry *d = DT(e);
	id w = d->reps ? mkd_status_scene_representative(d->reps) : nil;
	id root = w ? MID(w, "contentView") : nil;
	int armed;
	mkd_st.ptime = mkd_uptime();
	mkd_st.pclick_ts = ts;
	objc_storeWeak(&mkd_st.pentry, e);
	armed = mod_sw_arm(e);
	if (mkd_status_scene_press(root ? root : d->root, sec))
		return 1;
	if (armed)
		tray_switch_finish(nil);
	clear_pentry(e);
	return 0;
}
const char *
remax(const char *arg)
{
	id ps = mkd_status_accessibility_request(arg), e, it, hd;
	const char *rep = "ERROR: no accessible status item.\n", *id_str;
	char *id_end = NULL;
	uint64_t target_id = 0;

	if (!ps)
		return "ERROR: malformed accessibility action.\n";
	if (!mkd_st.inst)
		return rep;
	id_str = mkd_cstr(mkd_at(ps, 0));
	if (!id_str || !*id_str)
		return rep;
	target_id = strtoull(id_str, &id_end, 10);
	if (!id_end || *id_end)
		return rep;
	e = eby(EB_ID, 0, target_id);
	if (!e || (!DT(e)->rast && !DT(e)->scene) || !DT(e)->svis)
		return rep;
	CFRetain(e);
	if (DT(e)->scene) {
		if (mkd_count(ps) == 1 && prsc(e, 0, 0.0))
			rep = "PASS: accessibility press delivered.\n";
		CFRelease(e);
		return rep;
	}
	it = eitem(e);
	if (!it || !MB(it, "isVisible")) {
		CFRelease(e);
		return rep;
	}
	rep = "ERROR: accessibility action unavailable.\n";
	objc_storeWeak(&mkd_st.pentry, e);
	mod_sw_arm(e);
	hd = e;
	if (mkd_status_accessibility_request_context(
		    CTRL(DT(e)), MID(it, "menu") != 0, ps, ewinnum(e),
		    ^(id ev) {
		      setcev(ev);
		    },
		    ^BOOL {
		      return present(hd, 0);
		    })) {
		rep = "PASS: accessibility press delivered.\n";
	} else if (mkd_count(ps) == 1) {
		if (mkd_status_item_has_expanded(it)) {
			exp_toggle(e, it, mkd_uptime());
			rep = "PASS: accessibility press delivered.\n";
		} else if (mkd_responds(it, "delegate")) {
			id dlg = MID(it, "delegate");

			if (dlg &&
			    mkd_responds(dlg, "accessibilityPerformPress") &&
			    MB(dlg, "accessibilityPerformPress"))
				rep = "PASS: accessibility press delivered.\n";
		}
	}
	CFRelease(e);
	return rep;
}
const char *
remin(const char *arg)
{
	id e, it;
	struct entry *d;
	struct mkd_status_input in;
	const char *ok;
	if (!mkd_status_input_parse(arg, &in))
		return "ERROR: malformed remote-input.\n";
	if (!mkd_st.inst || !(e = eby(EB_ID, 0, in.identity)) ||
	    (!(d = DT(e))->rast && !d->scene))
		return "ERROR: no such raster item.\n";
	ok = d->scene ? "PASS: scene input delivered.\n" :
	                "PASS: input delivered.\n";
	if (st_replay_dup(e, &in))
		return ok;
	if (mkd_popup_session_active(&mkd_st.st_sess) &&
	    e != mkd_st.st_cur_e && (d->scene || !MID(eitem(e), "menu"))) {
		if ((MASK(in.type) & M_DN) && d->svis) {
			unsigned long fl = in.hasflags ? in.flags :
			                                 MSG(unsigned long,
			                                     CLS("NSEvent"),
			                                     "modifierFlags");
			capture_st_replay(
				e,
				CGPointMake(d->pslot.origin.x + in.point.x,
				            d->pslot.origin.y + in.point.y),
				input_btn(in.type, in.button), fl, in.time);
			mkd_popup_session_cancel(&mkd_st.st_sess, 1);
			return ok;
		}
		if (mkd_st.st_replay.pending && mkd_st.st_replay.entry == e &&
		    (MASK(in.type) & M_UP))
			return ok;
	}
	if ((MASK(in.type) & M_DN) && d->svis) {
		mkd_st.pclick_ts = in.time;
		mkd_st.ptime = mkd_uptime();
	}
	if (!mkd_popup_session_active(&mkd_st.st_sess) &&
	    (MASK(in.type) & M_DN)) {
		objc_storeWeak(&mkd_st.st_in_e, e);
		mkd_st.st_in_btn = input_btn(in.type, in.button);
		mkd_st.st_in_ts = in.time;
		mkd_st.st_in_at = mkd_uptime();
	}
	if (d->scene) {
		int drop = 0;
		if (!d->svis)
			return "ERROR: status item is not visible.\n";
		if (!d->ap && (in.type == ENT || in.type == EXT))
			set_hov(e, in.type == ENT);
		else if (in.type == LD || in.type == RD) {
			d->pbtn = in.type == LD ? 1 : 2;
			drop = CGRectContainsPoint(
				       (CGRect){ CGPointZero, ECELL(d) },
				       in.point) &&
			       !prsc(e, in.type == RD, in.time);
		} else if (in.type == LU || in.type == RU)
			drop = 2;
		if (drop) {
			d->pbtn = 0;
			if (drop == 1)
				return "ERROR: scene action unavailable.\n";
		}
		return "PASS: scene input delivered.\n";
	}
	if (!(it = eitem(e)) || !MB(it, "isVisible") || !d->svis)
		return "ERROR: status item is not visible.\n";
	deliv(e, in);
	return "PASS: input delivered.\n";
}
