/* ControlCenter ModuleWindow and BentoBackdrop hooks. */
#include "status-internal.h"
#include "../panel/window-query.h"

const uint8_t cc_uuid[16] = { 0x88, 0x52, 0x73, 0xcf, 0xc3, 0x96, 0x35, 0x70,
                              0x83, 0x4a, 0x4a, 0x40, 0x48, 0x45, 0x2f, 0xd9 };

id
pget(void)
{
	id e = mkd_ar(objc_loadWeakRetained(&mkd_st.pentry));
	return e && DT(e)->scene && mkd_uptime() - mkd_st.ptime > 0.5 ?
	               (objc_storeWeak(&mkd_st.pentry, 0), (id)0) :
	               e;
}
static int
mod_is_bottom(id w)
{
	id e = w && mkd_st.mods ? MSG1(id, mkd_st.mods, "objectForKey:", id, w) : nil;
	if (!e)
		e = pget();
	return e && DT(e)->svis ? CGRectGetMidY(DT(e)->pslot) <
	                                  CGRectGetMidY(mkd_frame(sscr(e))) :
	                          mkd_st.ploc == MKD_PANEL_LOCATION_BOTTOM;
}
void
mod_sync_top_pad(id w, int force_restore)
{
	struct mod_top_pad *st = POD(w, &mkd_st.tpkey, struct mod_top_pad, 0);
	void *owner = NULL, *pc, *mod;
	double *topp, target;
	int is_bento, dirty = 0;
	if (force_restore && !st)
		return;
	if (!mkd_st.cc_pad.ok || !w ||
	    !(owner = mkd_st.cc_pad.weak_load((char *)w + mkd_st.cc_pad.win_owner)) ||
	    !ALGN(owner) ||
	    !is_sub(object_getClass((id)owner), mkd_st.cc_pad.mc_cls) ||
	    malloc_size(owner) < (size_t)mkd_st.cc_pad.mc_pc + sizeof(void *) ||
	    malloc_size(owner) < (size_t)mkd_st.cc_pad.mc_mod + sizeof(void *) ||
	    !(pc = *(void **)((char *)owner + mkd_st.cc_pad.mc_pc)) || !ALGN(pc) ||
	    !is_sub(object_getClass((id)pc), mkd_st.cc_pad.mpc_cls) ||
	    malloc_size(pc) < (size_t)mkd_st.cc_pad.mpc_insets + 32) {
		if (force_restore)
			mkd_setassoc(w, (&mkd_st.tpkey), nil);
		goto out;
	}
	mod = *(void **)((char *)owner + mkd_st.cc_pad.mc_mod);
	topp = (double *)((char *)pc + mkd_st.cc_pad.mpc_insets);
	is_bento =
		ALGN(mod) && is_sub(object_getClass((id)mod), mkd_st.cc_pad.bb_cls);
	if (!force_restore && mkd_st.inst && mod_is_bottom(w)) {
		target = popup_top_pad_target(is_bento, *topp);
		if (!st || !st->active || fabs(*topp - target) > 0.5) {
			if ((st = POD(w, &mkd_st.tpkey, struct mod_top_pad, 1)))
				*st = (struct mod_top_pad){ *topp,
				                            target - *topp,
				                            1 };
			*topp = target, dirty = 1;
		}
	} else if ((st && st->active) || force_restore) {
		if (st && st->active && fabs(*topp - st->orig_top) > 0.5)
			*topp = st->orig_top, dirty = 1;
		mkd_setassoc(w, (&mkd_st.tpkey), nil);
	}
	if (dirty)
		MV1(MID(w, "contentView"), "setNeedsLayout:", BOOL, YES);
out:
	if (owner)
		mkd_st.cc_pad.swift_rel(owner);
}
static void
bd_apply(id s, const CGRect *nb, const CGPoint *np, int lay)
{
	struct bd_state *st = POD(s, &mkd_st.bdkey, struct bd_state, 0);
	int flips = 0, y_up, do_ext = 0;
	id p, r = s, ks, w, cv, sv;
	unsigned long i, n;
	double ext;
	CGRect bnd, eb;
	CGPoint pos, ep;
	IMP bimp, pimp;
	SEL s_bnd = MKD_SEL("setBounds:");
	SEL s_pos = MKD_SEL("setPosition:");
	if (!st && (!mkd_st.inst || (mkd_st.ploc != MKD_PANEL_LOCATION_BOTTOM &&
	                      (!mkd_st.mods || !mkd_count(mkd_st.mods))))) {
		if (!lay) {
			mkd_st.bd_in++;
			if (nb &&
			    (bimp = mkd_addhook_next((&mkd_st.bdhk[BH_BND]), s_bnd)))
				((void (*)(id, SEL, CGRect))bimp)(s, s_bnd,
				                                  *nb);
			if (np &&
			    (pimp = mkd_addhook_next((&mkd_st.bdhk[BH_POS]), s_pos)))
				((void (*)(id, SEL, CGPoint))pimp)(s, s_pos,
				                                   *np);
			mkd_st.bd_in--;
		}
		return;
	}
	for (p = MID(s, "superlayer"); p; p = MID(p, "superlayer")) {
		flips += !!MB(p, "isGeometryFlipped");
		r = p;
	}
	y_up = !(flips & 1);
	if (mkd_st.inst) {
		do_ext = mkd_st.ploc == MKD_PANEL_LOCATION_BOTTOM;
		if (mkd_st.mods && mkd_count(mkd_st.mods))
			for (ks = MID(MID(mkd_st.mods, "keyEnumerator"),
			              "allObjects"),
			    i = 0, n = mkd_count(ks);
			     i < n; i++) {
				w = mkd_at(ks, i);
				cv = MID(w, "contentView");
				sv = cv ? MID(cv, "superview") : nil;
				if ((cv && MID(cv, "layer") == r) ||
				    (sv && MID(sv, "layer") == r)) {
					do_ext = mod_is_bottom(w);
					break;
				}
			}
	}
	ext = do_ext ? 30.0 : 0.0;
	if (lay && ((!st && ext == 0.0) ||
	            (st && fabs(ext - st->applied_ext) <= 0.5 &&
	             y_up == st->applied_up)))
		return;
	if (!st && !(st = POD(s, &mkd_st.bdkey, struct bd_state, 1)))
		return;
	if (nb) {
		st->raw_bounds = *nb;
		st->has_bounds = 1;
	}
	if (np) {
		st->raw_pos = *np;
		st->has_pos = 1;
	}
	bnd = st->has_bounds ? st->raw_bounds : mkd_bounds(s);
	pos = st->has_pos ? st->raw_pos : MSG(CGPoint, s, "position");
	if (lay) {
		st->raw_bounds = bnd;
		st->raw_pos = pos;
		st->has_bounds = 1;
		st->has_pos = 1;
	}
	if (mkd_st.bds)
		mkd_add(mkd_st.bds, s);
	popup_backdrop_extend(bnd, pos, MSG(CGPoint, s, "anchorPoint"), ext,
	                      y_up, &eb, &ep);
	st->applied_ext = ext;
	st->applied_up = y_up;
	if (lay)
		mkd_tx_begin();
	mkd_st.bd_in++;
	if ((nb || lay) && (bimp = mkd_addhook_next((&mkd_st.bdhk[BH_BND]), s_bnd)))
		((void (*)(id, SEL, CGRect))bimp)(s, s_bnd, eb);
	if ((np || lay || (nb && st->has_pos)) &&
	    (pimp = mkd_addhook_next((&mkd_st.bdhk[BH_POS]), s_pos)))
		((void (*)(id, SEL, CGPoint))pimp)(s, s_pos, ep);
	mkd_st.bd_in--;
	if (lay)
		mkd_tx_commit();
}
static void
bd_setbounds(id s, SEL c, CGRect b)
{
	mkd_st.bd_in || MID(s, "modelLayer") != s ?
		((void (*)(id, SEL, CGRect))mkd_addhook_next((&mkd_st.bdhk[BH_BND]),
		                                              c))(s, c, b) :
		bd_apply(s, &b, NULL, 0);
}
static void
bd_setpos(id s, SEL c, CGPoint p)
{
	mkd_st.bd_in || MID(s, "modelLayer") != s ?
		((void (*)(id, SEL, CGPoint))mkd_addhook_next((&mkd_st.bdhk[BH_POS]),
		                                               c))(s, c, p) :
		bd_apply(s, NULL, &p, 0);
}
static void
bd_layout(id s, SEL c)
{
	if (!mkd_st.bd_in && MID(s, "modelLayer") == s)
		bd_apply(s, NULL, NULL, 1);
	((void (*)(id, SEL))mkd_addhook_next((&mkd_st.bdhk[BH_LAY]), c))(s, c);
}
static void
mod_clear_watch(id w)
{
	id a = w ? mkd_assoc(w, (&mkd_st.wkey)) : nil;
	unsigned long i, n;
	if (!a)
		return;
	for (i = 1, n = mkd_count(a); i < n; i++)
		RM_OBS(mkd_nc(), mkd_at(a, i));
	mkd_setassoc(w, (&mkd_st.wkey), nil);
}
void
mod_repin(id win)
{
	if (mkd_st.inst && win && !mkd_st.mod_in && MB(win, "isVisible") &&
	    MSG1(id, mkd_st.mods, "objectForKey:", id, win))
		MV1(win, FTL, CGPoint,
		    CGPointMake(CGRectGetMinX(mkd_frame(win)),
		                CGRectGetMaxY(mkd_frame(win))));
}
static void
mod_watch_content(id w, int settled)
{
	id rt, ss, v, c_in = nil, c_any = nil, c, prev, a, tok, wtok = nil;
	CGRect b, f;
	CGFloat area, b_in = 0, b_any = 0;
	unsigned long i, n;
	unsigned long long tag;
	__block CGRect last;
	if (!w || !mkd_st.inst)
		return;
	rt = MID(w, "contentView"), ss = rt ? MID(rt, "subviews") : nil;
	b = rt ? mkd_bounds(rt) : CGRectZero;
	for (i = 0, n = mkd_count(ss); i < n; i++) {
		v = mkd_at(ss, i), f = mkd_frame(v);
		if (MB(v, "isHidden") || MD(v, "alphaValue") <= 0 ||
		    mkd_empty_rect(f))
			continue;
		area = f.size.width * f.size.height;
		if (!CGRectEqualToRect(f, b) && CGRectContainsRect(b, f) &&
		    area > b_in)
			c_in = v, b_in = area;
		if (area > b_any)
			c_any = v, b_any = area;
	}
	if (!(c = c_in ? c_in : (!settled ? (c_any ? c_any : rt) : nil)))
		return;
	tag = ((unsigned long long)(uintptr_t)c) | (settled ? 0ULL : 1ULL);
	if ((prev = mkd_assoc(w, (&mkd_st.wkey))) && mkd_count(prev) >= 1 &&
	    mkd_u64v(mkd_at(prev, 0)) == tag)
		return;
	last = mkd_frame(c), mod_clear_watch(w),
	MV1(c, "setPostsFrameChangedNotifications:", BOOL, YES);
	tok = mkd_addobs(mkd_nc(), NSViewFrameDidChangeNotification, c, 0,
	                  ^(id note) {
			    id vw = MID(note, "object"),
			       win = vw ? MID(vw, "window") : nil;
			    CGRect frame = vw ? mkd_frame(vw) : CGRectZero;
			    if (!win || (!mkd_assoc(win, (&mkd_st.phkey)) &&
			                 CGRectEqualToRect(frame, last)))
				    return;
			    last = frame, mod_repin(win);
			  });
	if (!settled)
		wtok = mkd_addobs(mkd_nc(), NSWindowDidResizeNotification, w,
		                   0, ^(id note) {
				     mod_repin(MID(note, "object"));
				   });
	if (tok || wtok)
		a = mkd_arr(), mkd_add(a, mkd_u64(tag)),
		tok ? (mkd_add(a, tok), ++mkd_st.nobs) : 0,
		wtok ? (mkd_add(a, wtok), ++mkd_st.nobs) : 0,
		mkd_setassoc(w, (&mkd_st.wkey), a);
}
static void
mod_unhold_alpha(id w)
{
	id ah = w ? mkd_assoc(w, (&mkd_st.phkey)) : nil;
	double a;
	if (w)
		mkd_setassoc(w, (&mkd_st.rkey), nil);
	if (ah)
		a = mkd_double(ah),
		MV1(w, "setAlphaValue:", double, a > 0 ? a : 1),
		mkd_setassoc(w, (&mkd_st.phkey), nil);
}
void
mod_cancel_hold_tmr(id w)
{
	int i;
	for (i = 0; i < 4; i++) {
		id cur;
		dispatch_source_t t;
		if (!mkd_st.ph_tmrs[i].tmr)
			continue;
		cur = mkd_weak_load(mkd_st.ph_tmrs[i].wk);
		if (!w || !cur || cur == w) {
			t = mkd_st.ph_tmrs[i].tmr;
			mkd_st.ph_tmrs[i].tmr = NULL, mkd_st.ph_tmrs[i].wk = NULL;
			dispatch_source_cancel(t), dispatch_release(t);
			if (!w && cur)
				mod_unhold_alpha(cur);
		}
		mkd_rel(cur);
	}
}
static void
mod_clear_hold(id w)
{
	mod_cancel_hold_tmr(w), mod_unhold_alpha(w);
}
static void
mod_sync_event_shape(id w, int restore)
{
	long wnum;
	CGRect wf;
	struct mod_margin *mm;
	id e;
	struct PopupMargin m;
	double top, bot;

	if (!w || (wnum = mkd_winnum(w)) <= 0)
		return;
	wf = mkd_frame(w);
	if (wf.size.width <= 0.0 || wf.size.height <= 0.0)
		return;
	if (restore || !mkd_st.inst) {
		mkd_panel_input_region(
			(uint32_t)wnum,
			CGRectMake(0.0, 0.0, wf.size.width, wf.size.height));
		return;
	}
	mm = POD(w, &mkd_st.pmkey, struct mod_margin, 0);
	if (mm) {
		m = mm->m;
	} else if (mkd_st.mods &&
	           (e = MSG1(id, mkd_st.mods, "objectForKey:", id, w)) &&
	           DT(e)->has_mod_m) {
		m = DT(e)->mod_m;
	} else {
		return;
	}
	top = m.top > 0.0 ? m.top : 0.0;
	bot = m.bottom > 0.0 ? m.bottom : 0.0;
	if (wf.size.height - top - bot < 40.0)
		return;
	mkd_panel_input_region((uint32_t)wnum,
	                       CGRectMake(0.0, top, wf.size.width,
	                                  wf.size.height - top - bot));
}
void
mod_reset(id w)
{
	mod_sync_event_shape(w, 1);
	mod_sync_top_pad(w, 1), mod_clear_hold(w), mod_clear_watch(w);
	mkd_setassoc(w, (&mkd_st.pmkey), nil),
		mkd_setassoc(w, (&mkd_st.popkey), nil);
}
static void
mod_sw_close_win(id w, int do_ord, int compact)
{
	id me;
	IMP nx;
	if (!w)
		return;
	me = mkd_st.mods ? MSG1(id, mkd_st.mods, "objectForKey:", id, w) : nil,
	mod_pop_close(w, compact);
	if (do_ord && MB(w, "isVisible"))
		mkd_st.modhk[MH_ORD].hooked &&
				(nx = mkd_addhook_next(
					 (&mkd_st.modhk[MH_ORD]),
					 sel_registerName(
						 "orderWindow:relativeTo:"))) ?
			((void (*)(id, SEL, long, long))nx)(
				w, sel_registerName("orderWindow:relativeTo:"),
				0, 0) :
			MV1(w, "orderOut:", id, nil);
	if (mkd_st.mods)
		mkd_del(mkd_st.mods, w);
	expopen(me, NO), mod_reset(w);
	if (do_ord && compact && mkd_st.inst)
		mkd_status_compact_memory(1);
}
void
mod_sw_flush(id skip_win)
{
	id hw = mkd_weak_load(mkd_st.mod_sw_wk);
	id sw = skip_win ? (id)CFRetain(skip_win) :
	                   mkd_weak_load(mkd_st.mod_sw_skip_wk);
	dispatch_source_t t = mkd_st.mod_sw_tmr;
	mkd_st.mod_hold = 0;
	if (t)
		mkd_st.mod_sw_tmr = NULL, dispatch_source_cancel(t),
		dispatch_release(t);
	mkd_weak_release(mkd_st.mod_sw_wk), mkd_st.mod_sw_wk = NULL;
	mkd_weak_release(mkd_st.mod_sw_skip_wk), mkd_st.mod_sw_skip_wk = NULL;
	if (hw) {
		if (hw != sw)
			mod_sw_close_win(hw, 1, sw == nil);
		CFRelease(hw);
	}
	mkd_rel(sw);
}
static void
mod_sw_flush_after_commit(id skip_win)
{
	id hw = mkd_weak_load(mkd_st.mod_sw_wk);
	if (!hw || hw == skip_win || !mkd_st.mod_sw_tmr) {
		mkd_rel(hw);
		mod_sw_flush(skip_win);
		return;
	}
	mkd_rel(hw);
	mkd_st.mod_hold = 0;
	mkd_weak_release(mkd_st.mod_sw_skip_wk);
	mkd_st.mod_sw_skip_wk = skip_win ? mkd_weak_new(skip_win) : NULL;
	/* Wait one vsync so CARenderServer presents the newly flushed popup
	 * before SLSOrderWindow(0) removes the previous popup window. */
	dispatch_source_set_timer(
		mkd_st.mod_sw_tmr,
		dispatch_time(DISPATCH_TIME_NOW, 16LL * NSEC_PER_MSEC),
		DISPATCH_TIME_FOREVER, 2LL * NSEC_PER_MSEC);
}
void
close_mods(void)
{
	id ks = mkd_st.mods ? mkd_map_keys(mkd_st.mods) : nil, w;
	unsigned long i, n;
	mod_sw_flush(nil);
	for (i = 0, n = mkd_count(ks); i < n; i++)
		if (MB((w = mkd_at(ks, i)), "isVisible"))
			MV1(w, "orderOut:", id, nil);
}
int
mod_sw_arm(id e)
{
	id ks, w, me, hw;
	unsigned long i, n;
	int vis_other = 0;
	dispatch_source_t t;
	if (!mkd_st.inst || !mkd_st.mods || !e)
		return 0;
	hw = mkd_weak_load(mkd_st.mod_sw_wk);
	if (hw && MSG1(id, mkd_st.mods, "objectForKey:", id, hw) == e)
		return CFRelease(hw), mod_sw_flush(nil), 0;
	mkd_rel(hw);
	for (ks = mkd_map_keys(mkd_st.mods), i = 0, n = mkd_count(ks);
	     i < n && !vis_other; i++)
		w = mkd_at(ks, i),
		me = MSG1(id, mkd_st.mods, "objectForKey:", id, w),
		vis_other = MB(w, "isVisible") && !mkd_assoc(w, (&mkd_st.phkey)) &&
		            me && me != e;
	if (!vis_other)
		return 0;
	mkd_st.mod_hold = 1;
	if (!mkd_st.mod_sw_tmr &&
	    (t = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0,
	                                dispatch_get_main_queue()))) {
		dispatch_group_enter(mkd_calls());
		dispatch_source_set_cancel_handler(t, ^{
		  dispatch_group_leave(mkd_calls());
		});
		dispatch_source_set_event_handler(t, ^{
		  mod_sw_flush(nil);
		});
		mkd_st.mod_sw_tmr = t, dispatch_resume(t);
	}
	if (mkd_st.mod_sw_tmr)
		dispatch_source_set_timer(mkd_st.mod_sw_tmr,
		                          dispatch_time(DISPATCH_TIME_NOW,
		                                        150LL * NSEC_PER_MSEC),
		                          DISPATCH_TIME_FOREVER,
		                          15LL * NSEC_PER_MSEC);
	return 1;
}
static void
mod_finish_hold(id s)
{
	mod_clear_hold(s);
	mod_sync_event_shape(s, 0);
	MV(s, "displayIfNeeded");
	mkd_tx_commit(), MV(CLS("CATransaction"), "flush");
	if (mkd_st.mod_hold)
		mod_sw_flush_after_commit(s);
}
static void
mod_arm_hold_tmr(id w)
{
	int i, slot = -1;
	struct mkd_weak *wk;
	dispatch_source_t t;
	if (!w)
		return;
	mod_cancel_hold_tmr(w);
	for (i = 0; i < 4 && slot < 0; i++)
		if (!mkd_st.ph_tmrs[i].tmr)
			slot = i;
	if (slot < 0 || !(wk = mkd_weak_new(w)))
		return;
	if (!(t = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0,
	                                 dispatch_get_main_queue())))
		return mkd_weak_release(wk);
	dispatch_group_enter(mkd_calls());
	dispatch_source_set_cancel_handler(t, ^{
	  mkd_weak_release(wk), dispatch_group_leave(mkd_calls());
	});
	dispatch_source_set_event_handler(t, ^{
	  id lt = mkd_weak_load(wk);
	  int j;
	  for (j = 0; j < 4; j++)
		  if (mkd_st.ph_tmrs[j].wk == wk) {
			  dispatch_source_t s = mkd_st.ph_tmrs[j].tmr;
			  mkd_st.ph_tmrs[j].tmr = NULL, mkd_st.ph_tmrs[j].wk = NULL;
			  dispatch_source_cancel(s), dispatch_release(s);
			  break;
		  }
	  if (lt) {
		  if (mkd_assoc(lt, (&mkd_st.phkey)))
			  mkd_tx_begin(),
				  mkd_st.inst ? MV1(lt, FTL, CGPoint,
				             CGPointMake(
						     CGRectGetMinX(
							     mkd_frame(lt)),
						     CGRectGetMaxY(mkd_frame(
							     lt)))) :
					 (void)0,
				  mod_finish_hold(lt);
		  CFRelease(lt);
	  }
	});
	mkd_st.ph_tmrs[slot].wk = wk, mkd_st.ph_tmrs[slot].tmr = t;
	dispatch_source_set_timer(
		t, dispatch_time(DISPATCH_TIME_NOW, 50LL * NSEC_PER_MSEC),
		DISPATCH_TIME_FOREVER, 5LL * NSEC_PER_MSEC);
	dispatch_resume(t);
}
static void
mod_sched_retry(id w)
{
	struct mod_retry *r;
	id lt;
	if (!mkd_st.inst || !w || !mkd_assoc(w, (&mkd_st.phkey)) ||
	    !(r = POD(w, &mkd_st.rkey, struct mod_retry, 1)) || r->armed ||
	    r->tries >= 4)
		return;
	r->tries++, r->armed = 1, lt = (id)CFRetain(w),
		    dispatch_group_enter(mkd_calls());
	dispatch_async(dispatch_get_main_queue(), ^{
	  struct mod_retry *rr = POD(lt, &mkd_st.rkey, struct mod_retry, 0);
	  if (rr)
		  rr->armed = 0;
	  if (mkd_st.inst && rr && mkd_assoc(lt, (&mkd_st.phkey)) && MB(lt, "isVisible"))
		  MV1(lt, FTL, CGPoint,
		      CGPointMake(CGRectGetMinX(mkd_frame(lt)),
			          CGRectGetMaxY(mkd_frame(lt))));
	  CFRelease(lt), dispatch_group_leave(mkd_calls());
	});
}
static int
mod_unsettled(struct PopupMargin m, CGSize sz, double extra_top)
{
	double dt;
	if (extra_top > 0.5 && m.top >= extra_top - 0.5)
		dt = fmin(extra_top, m.top), m.top -= dt, sz.height -= dt;
	return m.top < -0.5 || m.bottom < -0.5 || m.left < -0.5 ||
	       m.right < -0.5 ||
	       (sz.height > 0 && (m.top > fmax(64.0, sz.height * 0.12) ||
	                          sz.height - m.top - m.bottom < 40.0)) ||
	       (sz.width > 0 && sz.width - m.left - m.right < 40.0);
}
static CGPoint
bmod(id w, CGPoint pt, CGSize sz, int fr, int *setp)
{
	id pr = pget(), kn, rm, rw, e, inf;
	CGRect nat, wf;
	CGSize pre_sz, psz;
	struct mkd_popup_anchor anc;
	struct PopupMargin m, cm;
	struct mod_top_pad *tp;
	struct mod_margin *mm;
	CGFloat lo, hi;
	double etop;
	int laid, settled = 1, uns, hm, resizing;
	struct entry *d;
	pre_sz = mkd_frame(w).size;
	resizing = !CGSizeEqualToSize(sz, pre_sz);
	mod_sync_top_pad(w, 0), mkd_st.mod_in++;
	if (setp)
		*setp = 1;
	if (fr && pr && !DT(pr)->scene)
		mkd_set(mkd_st.mods, w, pr);
	kn = pr && fr ? 0 : MSG1(id, mkd_st.mods, "objectForKey:", id, w);
	if (pr && DT(pr)->scene && DT(pr)->svis && (!kn || kn == pr))
		kn = pr, mkd_set(mkd_st.mods, w, kn);
	if (kn && DT(kn)->scene) {
		if (!DT(kn)->svis)
			return mkd_st.mod_in--, pt;
		if (MB(w, "isVisible"))
			expopen(kn, YES);
		e = kn;
		goto place;
	}
	rm = kn ? kn : pr;
	rw = rm && DT(rm)->root ? MID(DT(rm)->root, "window") : nil;
	nat = rw ? mkd_frame(rw) :
	           (rm && DT(rm)->orig ? mkd_frame(DT(rm)->orig) :
	                                 CGRectZero);
	if (rm && !CGRectIsEmpty(nat) && pt.y >= CGRectGetMinY(nat) - 8 &&
	    pt.y <= CGRectGetMaxY(nat) + 8)
		pt.x += DT(rm)->pslot.origin.x - nat.origin.x,
			pt.y += DT(rm)->pslot.origin.y - nat.origin.y;
	e = kn ? 0 : pr;
	if (ELIVE(e) &&
	    ((lo = CGRectGetMinY(DT(e)->pslot) - 8,
	      hi = CGRectGetMaxY(DT(e)->pslot) + 8,
	      (pt.y >= lo && pt.y <= hi) ||
	              (sz.height > 0 && pt.y - sz.height >= lo &&
	               pt.y - sz.height <= hi)) ||
	     (fr && !DT(e)->scene && CGRectIsEmpty(nat) && DT(e)->lc))) {
		objc_storeWeak(&mkd_st.pentry, 0), mkd_set(mkd_st.mods, w, e);
		inf = mkd_dict();
		mkd_put(inf, "expander",
		         mkd_boolean(
				 mkd_eqs(MID(mkd_ar(objc_loadWeakRetained(
						      (id *)&DT(e)->item)),
				              "autosaveName"),
				          "BentoBox")));
		MSG3(void, mkd_nc(),
		     "postNotificationName:object:userInfo:", id,
		     STR("org.makde.tray.popup-window"), id, w, id, inf);
	} else if (!ELIVE((e = kn))) {
		return mkd_st.mod_in--, pt;
	}
place:
	d = DT(e), anc = entry_anchor(e);
	m = mkd_popup_content(w, &laid);
	tp = POD(w, &mkd_st.tpkey, struct mod_top_pad, 0);
	etop = tp && tp->active ? tp->extra_top : 0.0;
	wf = mkd_frame(w), psz = resizing ? sz : wf.size;
	uns = !laid || mod_unsettled(m, wf.size, etop);
	mm = POD(w, &mkd_st.pmkey, struct mod_margin, 0);
	hm = mm && mm->tag == (uintptr_t)e ? (cm = mm->m, 1) :
	     d->has_mod_m && CGSizeEqualToSize(psz, d->mod_msz) ?
	                                     (cm = d->mod_m, 1) :
	                                     0;
	if (resizing) {
		settled = 0;
		if (d->has_mod_m && CGSizeEqualToSize(sz, d->mod_msz))
			m = d->mod_m;
		else if (uns && hm)
			m = cm;
	} else {
		if (uns && MB(w, "isVisible") && hm)
			return mkd_st.mod_in--, CGPointMake(CGRectGetMinX(wf),
			                             CGRectGetMaxY(wf));
		if (!uns) {
			if ((mm = POD(w, &mkd_st.pmkey, struct mod_margin, 1)))
				*mm = (struct mod_margin){ m, (uintptr_t)e };
			d->mod_m = m, d->mod_msz = wf.size, d->has_mod_m = 1;
			mkd_setassoc(w, (&mkd_st.rkey), nil);
		} else {
			settled = 0;
			if (hm)
				m = cm;
		}
	}
	mod_watch_content(w, settled);
	if (!settled) {
		if (setp)
			*setp = 0;
		if (mkd_assoc(w, (&mkd_st.phkey)))
			mod_sched_retry(w);
	}
	return mkd_st.mod_in--, mkd_popup_place(&anc, psz, m);
}
static CGRect
mod_reframe(id s, CGRect f, int *held_out)
{
	int fr, settled = 1;
	CGPoint np;
	if (held_out)
		*held_out = 0;
	if (!mkd_st.inst || !mkd_st.mods || mkd_st.mod_in)
		return f;
	fr = !MSG1(id, mkd_st.mods, "objectForKey:", id, s);
	if (!fr || pget()) {
		np = bmod(s, CGPointMake(CGRectGetMinX(f), CGRectGetMaxY(f)),
		          f.size, fr, &settled);
		if (MSG1(id, mkd_st.mods, "objectForKey:", id, s))
			f.origin = CGPointMake(np.x, np.y - f.size.height);
		if (held_out && settled && mkd_assoc(s, (&mkd_st.phkey)) != nil)
			*held_out = 1;
	}
	return f;
}
static void
mod_set_frame(id s, SEL c, CGRect f, BOOL disp, BOOL anm, int with_anm)
{
	int held = 0,
	    resizing = !CGSizeEqualToSize(f.size, mkd_frame(s).size), tx;
	f = mod_reframe(s, f, &held);
	tx = held || (resizing && mkd_st.inst && mkd_st.mods && !mkd_st.mod_in &&
	              MSG1(id, mkd_st.mods, "objectForKey:", id, s));
	if (tx)
		mkd_tx_begin();
	mkd_st.mod_in++;
	if (with_anm)
		((void (*)(id, SEL, CGRect, BOOL, BOOL))mkd_addhook_next(
			(&mkd_st.modhk[MH_ANM]), c))(
			s, c, f, disp,
			(held || mkd_assoc(s, (&mkd_st.phkey))) ? NO : anm);
	else
		((void (*)(id, SEL, CGRect, BOOL))mkd_addhook_next(
			(&mkd_st.modhk[MH_FRM]), c))(s, c, f, disp);
	mkd_st.mod_in--;
	if (held)
		mod_finish_hold(s);
	else {
		if (mkd_st.inst && mkd_st.mods && !mkd_st.mod_in &&
		    (resizing ? MSG1(id, mkd_st.mods, "objectForKey:", id,
		                     s) != nil :
		                mkd_assoc(s, (&mkd_st.phkey)) &&
		                        MB(s, "isVisible")))
			MV1(s, FTL, CGPoint,
			    CGPointMake(CGRectGetMinX(mkd_frame(s)),
			                CGRectGetMaxY(mkd_frame(s))));
		if (mkd_st.inst && mkd_st.mods &&
		    MSG1(id, mkd_st.mods, "objectForKey:", id, s))
			mod_sync_event_shape(s, 0);
		if (tx)
			mkd_tx_commit();
	}
}
static void
modfrm(id s, SEL c, CGRect f, BOOL disp)
{
	mod_set_frame(s, c, f, disp, NO, 0);
}
static void
modanm(id s, SEL c, CGRect f, BOOL disp, BOOL anm)
{
	mod_set_frame(s, c, f, disp, anm, 1);
}
static void
modorg(id s, SEL c, CGPoint o)
{
	CGRect f = mkd_frame(s);
	int held = 0;
	f.origin = o, f = mod_reframe(s, f, &held);
	if (held)
		mkd_tx_begin();
	mkd_st.mod_in++;
	((void (*)(id, SEL, CGPoint))mkd_addhook_next((&mkd_st.modhk[MH_ORG]), c))(
		s, c, f.origin);
	mkd_st.mod_in--;
	if (held)
		mod_finish_hold(s);
	else if (mkd_st.inst && mkd_st.mods &&
	         MSG1(id, mkd_st.mods, "objectForKey:", id, s))
		mod_sync_event_shape(s, 0);
}
static void
modtl(id s, SEL c, CGPoint pt)
{
	IMP nx = mkd_addhook_next((&mkd_st.modhk[MH_TL]), c);
	id kn = mkd_st.inst && mkd_st.mods ?
	                MSG1(id, mkd_st.mods, "objectForKey:", id, s) :
	                nil;
	CGRect wf = mkd_frame(s);
	CGPoint cur = CGPointMake(CGRectGetMinX(wf), CGRectGetMaxY(wf));
	int fr = mkd_st.inst && mkd_st.mods && !kn, settled = 1, held = 0;
	if (mkd_st.inst && mkd_st.mods && !mkd_st.mod_in) {
		pt = bmod(s, pt, wf.size, fr, &settled);
		cur = CGPointMake(CGRectGetMinX(mkd_frame(s)),
		                  CGRectGetMaxY(mkd_frame(s)));
		held = settled && mkd_assoc(s, (&mkd_st.phkey)) != nil;
		if (kn && settled && !held && MB(s, "isVisible") &&
		    fabs(pt.x - cur.x) < 0.5 && fabs(pt.y - cur.y) < 0.5) {
			mod_sync_event_shape(s, 0);
			return;
		}
	}
	if (held)
		mkd_tx_begin();
	mkd_st.mod_in++, ((void (*)(id, SEL, CGPoint))nx)(s, c, pt),
		mkd_st.mod_in--;
	if (held)
		mod_finish_hold(s);
	else if (mkd_st.inst && mkd_st.mods &&
	         MSG1(id, mkd_st.mods, "objectForKey:", id, s))
		mod_sync_event_shape(s, 0);
}
/* One press can show and retire a temporary module before the real one.
 * Keep the scene anchor until pget expires it or the next press replaces it.
 */
void
mod_shown(id w)
{
	id e = MSG1(id, mkd_st.mods, "objectForKey:", id, w), pending = pget();

	if (!e && pending && DT(pending)->scene && DT(pending)->svis) {
		e = pending;
		mkd_set(mkd_st.mods, w, e);
	}
	if (!e)
		return;
	if (!mkd_assoc(w, (&mkd_st.phkey))) {
		mod_repin(w);
		mod_sync_event_shape(w, 0);
	}
	expopen(e, YES);
	if (!mkd_assoc(w, (&mkd_st.popkey))) {
		mkd_setassoc(w, (&mkd_st.popkey), mkd_u64(IDV(e)));
		emit_popup_state(IDV(e), 1);
	}
}
static void
modord(id s, SEL c, long place, long other)
{
	IMP nx = mkd_addhook_next((&mkd_st.modhk[MH_ORD]), c), fimp;
	int settled = 1, fr, reused;
	CGRect f;
	CGPoint cur, np;
	double a;
	id me, pr, hw;
	if (!mkd_st.inst || !mkd_st.mods)
		return ((void (*)(id, SEL, long, long))nx)(s, c, place, other);
	if (place == 0) {
		if (mkd_st.mod_hold && MB(s, "isVisible") &&
		    !mkd_assoc(s, (&mkd_st.phkey))) {
			hw = mkd_weak_load(mkd_st.mod_sw_wk);
			if (hw != s) {
				if (hw)
					mod_sw_close_win(hw, 1, 0);
				mkd_weak_release(mkd_st.mod_sw_wk);
				mkd_st.mod_sw_wk = mkd_weak_new(s);
			}
			mkd_rel(hw);
			return;
		}
		me = MSG1(id, mkd_st.mods, "objectForKey:", id, s);
		((void (*)(id, SEL, long, long))nx)(s, c, place, other);
		mod_pop_close(s, 1);
		mkd_del(mkd_st.mods, s);
		expopen(me, NO), mod_reset(s);
		return mkd_status_compact_memory(1);
	}
	mkd_status_compact_cancel();
	hw = mkd_weak_load(mkd_st.mod_sw_wk);
	reused = hw && hw == s;
	mkd_rel(hw);
	if (reused ||
	    ((me = MSG1(id, mkd_st.mods, "objectForKey:", id, s)) && (pr = pget()) &&
	     pr != me && DT(pr)->scene && DT(pr)->svis))
		reused = 1, mod_sw_flush(s), mod_sw_close_win(s, 0, 0);
	fr = !MSG1(id, mkd_st.mods, "objectForKey:", id, s);
	if ((!fr || pget()) && (reused || !MB(s, "isVisible"))) {
		mkd_st.mod_in++, mod_sync_top_pad(s, 0), MV(s, "layoutIfNeeded"),
			mkd_st.mod_in--;
		f = mkd_frame(s),
		cur = CGPointMake(CGRectGetMinX(f), CGRectGetMaxY(f));
		np = bmod(s, cur, f.size, fr, &settled);
		if (!CGPointEqualToPoint(np, cur) &&
		    (fimp = mkd_addhook_next((&mkd_st.modhk[MH_TL]),
		                              sel_registerName(FTL))))
			mkd_st.mod_in++,
				((void (*)(id, SEL, CGPoint))fimp)(
					s, sel_registerName(FTL), np),
				mkd_st.mod_in--;
		if (!reused && !settled && !mkd_assoc(s, (&mkd_st.phkey)))
			a = MD(s, "alphaValue"),
			mkd_setassoc(s, (&mkd_st.phkey),
			              mkd_number(a > 0.0 ? a : 1.0)),
			MV1(s, "setAlphaValue:", double, 0.0),
			mod_arm_hold_tmr(s), mod_sched_retry(s);
	}
	if (mkd_st.mod_hold && !mkd_assoc(s, (&mkd_st.phkey))) {
		mkd_tx_begin();
		((void (*)(id, SEL, long, long))nx)(s, c, place, other);
		MV(s, "displayIfNeeded");
		mkd_tx_commit(), MV(CLS("CATransaction"), "flush");
		mod_sw_flush_after_commit(s);
	} else {
		((void (*)(id, SEL, long, long))nx)(s, c, place, other);
	}
	if (MB(s, "isVisible"))
		mod_shown(s);
}
void
remmon(id s, SEL c, id tok)
{
	size_t i;
	id cur;
	((void (*)(id, SEL, id))mkd_st.evh[EV_REM].original)(s, c, tok);
	for (i = 0; i < mkd_st.nmons;) {
		cur = mkd_weak_load(mkd_st.mons[i].wtok);
		if (!cur || cur == tok)
			mkd_rel(cur), mkd_weak_release(mkd_st.mons[i].wtok),
				mkd_rel((id)mkd_st.mons[i].orig),
				mkd_st.mons[i] = mkd_st.mons[--mkd_st.nmons];
		else
			mkd_rel(cur), i++;
	}
}
id
addmon(id s, SEL c, unsigned long long msk, id h)
{
	void (^orig)(id), (^wr)(id) = NULL;
	id tok;
	struct mkd_weak *wk;
	if (mkd_st.ag_on && (msk == 0x2ULL || msk == 0x0200000aULL))
		return nil;
	if (mkd_st.ag_on || !(msk & M_CLK))
		return ((id (*)(id, SEL, unsigned long long, id))mkd_st.evh[EV_ADD]
		                .original)(s, c, msk, h);
	orig = h ? (void (^)(id))MID(h, "copy") : NULL;
	if (orig)
		wr = ^(id ev) {
		  unsigned long t = MSG(unsigned long, ev, "type"), i, n;
		  CGPoint pt;
		  if (mkd_st.inst && (MASK(t) & M_CLK)) {
			  pt = evpt(ev);
			  for (i = 0, n = mkd_count(mkd_st.ents); i < n; i++)
				  if (DT(mkd_at(mkd_st.ents, i))->svis &&
				      CGRectContainsPoint(
					      DT(mkd_at(mkd_st.ents, i))->pslot, pt))
					  return;
		  }
		  orig(ev);
		};
	tok = ((id (*)(id, SEL, unsigned long long, id))mkd_st.evh[EV_ADD].original)(
		s, c, msk, (id)wr);
	if (orig && tok &&
	    vec_grow((void **)&mkd_st.mons, &mkd_st.cmons, mkd_st.nmons, sizeof(*mkd_st.mons)) &&
	    (wk = mkd_weak_new(tok)))
		mkd_st.mons[mkd_st.nmons++] = (struct mon_rec){ wk, orig, msk };
	else if (orig)
		mkd_rel((id)orig);
	return tok;
}
void
tim_recreate(id s, SEL c, id cb)
{
	if (mkd_st.inst && !mkd_popup_session_active(&mkd_st.st_sess) && !mkd_st.tim_open && !cb)
		return (void)(mkd_st.tim_dirty = 1);
	((void (*)(id, SEL, id))mkd_st.timrh.original)(s, c, cb);
}
void
tim_needs(id s, SEL c, id menu)
{
	if (mkd_st.tim_dirty && mkd_st.timrh.original)
		mkd_st.tim_dirty = 0, mkd_st.tim_open = 1,
		((void (*)(id, SEL, id))mkd_st.timrh.original)(
			s, sel_registerName("recreateMenu:"), nil),
		mkd_st.tim_open = 0;
	((void (*)(id, SEL, id))mkd_st.timmh.original)(s, c, menu);
}
static BOOL
modkey(id s, SEL c)
{
	return mkd_st.inst ? NO :
	              ((BOOL (*)(id, SEL))mkd_addhook_next((&mkd_st.modhk[MH_KEY]),
	                                                    c))(s, c);
}
static const struct addhook_desc mod_desc[MH_CNT] = {
	{ FTL, "v32@0:8{CGPoint=dd}16", (IMP)modtl },
	{ "orderWindow:relativeTo:", "v32@0:8q16q24", (IMP)modord },
	{ "setFrame:display:", "v52@0:8" DRECT "16B48", (IMP)modfrm },
	{ "setFrame:display:animate:", "v56@0:8" DRECT "16B48B52",
	  (IMP)modanm },
	{ "setFrameOrigin:", "v32@0:8{CGPoint=dd}16", (IMP)modorg },
	{ "canBecomeKeyWindow", "B16@0:8", (IMP)modkey },
},
                                 bd_desc[BH_CNT] = {
	{ "setBounds:", "v48@0:8" DRECT "16", (IMP)bd_setbounds },
	{ "setPosition:", "v32@0:8{CGPoint=dd}16", (IMP)bd_setpos },
	{ "layoutSublayers", "v16@0:8", (IMP)bd_layout },
};
void
mod_unhook_all(int fin)
{
	id ks, rv = nil, l, w;
	unsigned long j, n;
	mod_sw_flush(nil);
	mod_cancel_hold_tmr(nil);
	for (ks = mkd_map_keys(mkd_st.mods), j = 0, n = mkd_count(ks); j < n; j++) {
		w = mkd_at(ks, j);
		mod_pop_close(w, !fin);
		mod_reset(w);
	}
	objc_storeWeak(&mkd_st.pentry, 0);
	mkd_st.ptime = 0;
	mkd_assign((&mkd_st.mods), 0);
	if (mkd_st.bds) {
		struct bd_state *bs;
		rv = MID(mkd_st.bds, "allObjects");
		mkd_tx_begin();
		mkd_st.bd_in++;
		for (j = 0, n = mkd_count(rv); j < n; j++) {
			l = mkd_at(rv, j);
			if (!(bs = POD(l, &mkd_st.bdkey, struct bd_state, 0)))
				continue;
			if (bs->has_bounds)
				MV1(l, "setBounds:", CGRect, bs->raw_bounds);
			if (bs->has_pos)
				MV1(l, "setPosition:", CGPoint, bs->raw_pos);
			mkd_setassoc(l, (&mkd_st.bdkey), nil);
		}
		mkd_st.bd_in--;
		mkd_tx_commit();
	}
	addhooks_op(mkd_st.bdhk, Nil, bd_desc, BH_CNT, fin);
	if (rv) {
		mkd_tx_begin();
		for (j = 0, n = mkd_count(rv); j < n; j++) {
			l = mkd_at(rv, j);
			MV(l, "setNeedsLayout");
			MV(l, "layoutIfNeeded");
		}
		mkd_tx_commit();
	}
	mkd_assign((&mkd_st.bds), 0), mkd_st.cc_pad = (struct cc_pad_meta){ 0 };
	addhooks_op(mkd_st.modhk, Nil, mod_desc, MH_CNT, fin);
}
static Class
find_bento_backdrop(Class cabd)
{
	static const char pfx[] = "_TtC16ControlCenterApp";
	static const char sfx[] = "13BentoBackdrop";
	Class bd = objc_getClass("_TtC16ControlCenterAppP33_"
	                         "5D5BD54480E468CC0ABEE6E4DF5CEC36"
	                         "13BentoBackdrop");
	Class *cls, hit = Nil;
	unsigned n = 0, i;
	size_t pn = sizeof(pfx) - 1, sn = sizeof(sfx) - 1;
	if (bd)
		return bd;
	if (!cabd || !(cls = objc_copyClassList(&n)))
		return Nil;
	for (i = 0; i < n; i++) {
		const char *nm = class_getName(cls[i]);
		size_t len = nm ? strlen(nm) : 0;
		if (len >= pn + sn && !strncmp(nm, pfx, pn) &&
		    !strcmp(nm + len - sn, sfx) && is_sub(cls[i], cabd) &&
		    class_getInstanceVariable(cls[i], "maskLayer")) {
			if (hit) {
				free(cls);
				return Nil;
			}
			hit = cls[i];
		}
	}
	free(cls);
	return hit;
}
void
set_module_hooks(void)
{
	Class mt = objc_getClass("ControlCenterApp.ModuleWindow"),
	      wc = objc_getClass("NSWindow"), bd, cabd, cs[3], bb;
	Method bm = class_getInstanceMethod(wc, sel_registerName(FTL));
	Dl_info di;
	ptrdiff_t wo = 0, mp = 0, mm = 0, mi;
	struct mkd_ivar_desc iv[3] = {
		{ 0, "owner", NULL, 0, NULL, &wo },
		{ 1, "positionCoordinator", NULL, 0, NULL, &mp },
		{ 1, "module", NULL, 0, NULL, &mm },
	};
	Ivar iv_ins;
	void *wl, *sr;
	if (!mkd_st.hcust)
		return;
	if (!mt || !bm || !is_sub(mt, wc) ||
	    !EQ(method_getTypeEncoding(bm), "v32@0:8{CGPoint=dd}16") ||
	    !addhooks_op(mkd_st.modhk, mt, mod_desc, MH_CNT, 0)) {
		mkd_st.mst = "unavailable";
		return;
	}
	mkd_st.mst = "on";
	mkd_assign((&mkd_st.mods), MC("NSMapTable", "weakToWeakObjectsMapTable"));
	cabd = objc_getClass("CABackdropLayer");
	bd = find_bento_backdrop(cabd);
	if (bd && cabd && is_sub(bd, cabd) &&
	    class_getInstanceVariable(bd, "maskLayer") &&
	    addhooks_op(mkd_st.bdhk, bd, bd_desc, BH_CNT, 0) && !mkd_st.bds)
		mkd_assign((&mkd_st.bds), mkd_weakset());
	cs[0] = mt;
	cs[1] = objc_getClass("_TtC16ControlCenterApp15MenuCoordinator");
	cs[2] = objc_getClass(
		"_TtC16ControlCenterApp23MenuPositionCoordinator");
	bb = objc_getClass("_TtC16ControlCenterApp8BentoBox");
	if (mkd_st.cc_pad.ok ||
	    !mkd_symbol_in_image((const void *)mt,
	                         "/System/Library/CoreServices/"
	                         "ControlCenter.app/") ||
	    !dladdr((const void *)mt, &di) || !di.dli_fbase || !bb ||
	    !mkd_bind_ivars(cs, iv, 3))
		return;
	iv_ins = class_getInstanceVariable(cs[2], "shadowInsets");
	if (iv_ins)
		mi = ivar_getOffset(iv_ins);
	else if (mkd_symbol_uuid((const void *)mt, cc_uuid))
		mi = *(const ptrdiff_t *)((const char *)di.dli_fbase +
		                          0x95b068);
	else
		return;
	wl = dlsym(RTLD_DEFAULT, "swift_weakLoadStrong");
	sr = dlsym(RTLD_DEFAULT, "swift_release");
	if (wo > 0 && mp > 0 && mm > 0 && mi > 0 &&
	    (size_t)mi + 32 <= class_getInstanceSize(cs[2]) && wl && sr)
		mkd_st.cc_pad = (struct cc_pad_meta){ 1,  cs[1], cs[2], bb, wo,
		                               mp, mm,    mi,    wl, sr };
}
