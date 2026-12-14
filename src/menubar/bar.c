/* Global Menu runtime in an application with a menu bar. */
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <math.h>
#include <objc/message.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "../inject/calls.h"
#include "../inject/unload.h"
#include "../objc-hook.h"
#include "../objc.h"
#include "command-reply.h"
#include "menu-control.h"
#include "menu-model.h"
#include "native-events.h"
#include "native-titles.h"
#include "panel-geometry.h"
#include "popup-anchor.h"
#include "popup-hold.h"
#include "popup-menu.h"
#include "popup-place.h"
#include "popup-session.h"
#include "remote.h"
#include "spaces.h"
#include "surface.h"
#define MEND()                                                              \
        (mak4_menu_model_count(mdl) ?                                       \
                 CGRectGetMaxX(mak4_menu_model_entry(                       \
                                       mdl, mak4_menu_model_count(mdl) - 1) \
                                       ->rect) :                            \
                 stx)
#define EQ(s) (!strcmp(cmd, (s)))
#define ULL (unsigned long long)
#define RETON()                                                               \
        (!mak4_native_titles_start() ?                                        \
                 mak4_raise(NSInternalInconsistencyException,                 \
                            ("Native title producer retirement unavailable; " \
                             "integrated replacement cannot start.")) :       \
                 (void)0)
typedef struct mak4_menu_source MSrc;
extern id NSApp, NSInternalInconsistencyException,
	NSMenuDidBeginTrackingNotification, NSMenuDidEndTrackingNotification;
static struct mak4_menu_sources sr;
static struct mak4_panel_config pcfg;
static id vs, cfg, fnt, mdl, pub, obs;
static char skey[64 * 48 + 1];
static double ht, stx;
static int ins, fp, ov, pend, sp_pend, pop_open, pcfg_ok, track_fs;
static struct mak4_hook hks[2];
static size_t rb, ln, obn, att;
static CFMessagePortRef ctl;
static struct {
	double pr, dl, dms, pms, tms, mms;
	size_t op;
} tm = { -1, 0, -1, -1, -1, 0, 0 };
const char *mak4_menubar_bar_call(const char *cmd, const char *arg);
static void publish(int, int), sched(void),
	layout(const struct mak4_space_target *, size_t, const char *),
	restore(int);
static id
mkd(const char *k, ...)
{
	id d = mak4_dict();
	va_list a;
	for (va_start(a, k); *k; k += strlen(k) + 1)
		mak4_put(d, k, va_arg(a, id));
	va_end(a);
	return d;
}
static void
send_popup_dict(id b)
{
	id msg = mak4_remote_encode(b), d = msg ? mak4_ns_utf8(msg) : 0;
	CFStringRef ch =
		(CFStringRef)mak4_remote_channel("org.mak4.panel.host");
	CFMessagePortRef pt;
	SInt32 r = kCFMessagePortTransportError;
	if (!msg)
		return;
	if (d && ch && (pt = CFMessagePortCreateRemote(NULL, ch))) {
		r = CFMessagePortSendRequest(pt, 9, (CFDataRef)d, .01, 0, NULL,
		                             NULL);
		CFRelease(pt);
	}
	if (r != kCFMessagePortSuccess)
		mak4_dnc_post(
			mak4_remote_channel("org.mak4.panel.popup-state"), msg,
			0);
}
static void
send_popup_state(int open, unsigned long long idv)
{
	send_popup_dict(mkd("pid\0kind\0id\0open\0port\0",
	                    mak4_integer(getpid()), STR("menu"), mak4_u64(idv),
	                    mak4_integer(open ? 1 : 0),
	                    mak4_remote_own_port()));
}
static void
on_popup_repost(CGPoint pt, unsigned long btn, unsigned long mods, double ts,
                void *ctx)
{
	(void)ctx;
	if (!ins)
		return;
	send_popup_dict(mkd("pid\0kind\0from\0x\0y\0btn\0mods\0ts\0",
	                    mak4_integer(getpid()), STR("click"), STR("menu"),
	                    mak4_number(pt.x), mak4_number(pt.y),
	                    mak4_u64(btn), mak4_u64(mods), mak4_number(ts)));
}
static void
on_menu_state(int open, size_t idx, void *ctx)
{
	(void)ctx;
	if (open) {
		if (!ins)
			return;
		pop_open = 1;
		send_popup_state(1, (unsigned long long)idx);
	} else if (pop_open) {
		pop_open = 0;
		send_popup_state(0, (unsigned long long)idx);
	}
}
static MSrc *
fsrc(uint32_t id)
{
	size_t i;
	for (i = 0; i < sr.n && sr.v[i].id != id; i++)
		;
	return i < sr.n ? &sr.v[i] : 0;
}
struct Trk {
	int en, on, hset;
	id held, hprev, horig, hmn;
};
static void
tend(struct Trk *t)
{
	if (t->hprev && t->hmn)
		MV2(mak4_nc(), "postNotificationName:object:", id,
		    NSMenuDidEndTrackingNotification, id, t->hmn),
			mak4_responds(t->hprev, "_setNextMenu:") ?
				MV1(t->hprev, "_setNextMenu:", id, t->horig) :
				(void)0;
	if (t->hset)
		MV1(NSApp, "setHelpMenu:", id, t->horig);
	mak4_rel(t->hprev);
	mak4_rel(t->horig);
	mak4_rel(t->hmn);
	mak4_rel(t->held);
	if (t->on)
		mak4_menu_session_present(0, 0, 0);
	if (t->en)
		dispatch_group_leave(mak4_calls());
}
static id
help_prepare(id mn, struct Trk *tk)
{
	static const char fw[] =
		"/System/Library/PrivateFrameworks/Shortcut.framework/"
		"Shortcut";
	static int hinit;
	void *h;
	void (*fn)(void);
	id orig, prev;
	if (!hinit && (hinit = 1, (h = dlopen(fw, RTLD_LAZY))) &&
	    (fn = (void (*)(void))dlsym(h, "SCTInitShortcut")))
		fn();
	orig = MID(NSApp, "helpMenu"),
	tk->horig = orig ? (id)CFRetain(orig) : 0,
	MV1(NSApp, "setHelpMenu:", id, mn), tk->hset = 1,
	tk->hmn = (id)CFRetain(mn),
	MV2(mak4_nc(), "postNotificationName:object:", id,
	    NSMenuDidBeginTrackingNotification, id, mn);
	prev = mak4_responds(mn, "_previousMenu") ? MID(mn, "_previousMenu") :
	                                            0;
	return prev && prev != mn ? (tk->hprev = (id)CFRetain(prev), prev) :
	                            mn;
}
static void
readin(struct Mak4MenuInput *s)
{
	*s = (struct Mak4MenuInput){
		vs,
		mdl,
		&sr,
		ht,
		pcfg_ok && !track_fs ? pcfg.floating : 0,
		pcfg_ok ? pcfg.location == MAK4_PANEL_LOCATION_BOTTOM : 0
	};
}
static void
track(id v, long idx)
{
	struct Trk tk __attribute__((cleanup(tend))) = { 0 };
	struct mak4_popup_anchor anc;
	id it, sc, m, sh, mn, disp, ms, sc2;
	const struct Mak4MenuEntry *e;
	MSrc *rs;
	CGRect scr, bs, tslot;
	double eg, psp, now;
	long pos;
	dispatch_group_enter(mak4_calls());
	tk.en = 1;
	tk.held = mak4_menu_view_data(v)->entries;
	tk.held = tk.held ? (id)CFRetain(tk.held) : 0;
	if (!(e = tk.held ? mak4_menu_model_entry(tk.held, (size_t)idx) : 0))
		return;
	it = e->item;
	if (!(sc = MID(it, "submenu")))
		MV(MID(NSApp, "mainMenu"), "update");
	if (!MB(it, "isEnabled"))
		return;
	if (!sc)
		return (m = MID(it, "menu")) &&
		                       (pos = MSG1(long, m, "indexOfItem:", id,
		                                   it)) >= 0 ?
		               MV1(m, "performActionForItemAtIndex:", long,
		                   pos) :
		               (void)0;
	if (!(sh = mak4_popup_menu_create_deferred(sc)))
		mak4_raise(NSInternalInconsistencyException,
		           "Cannot create popup menu");
	mn = mak4_popup_menu_display(sh), m = MID(NSApp, "helpMenu"),
	disp = (m ? sc == m : mak4_eqs(MID(sc, "title"), "Help")) ?
	               (mak4_popup_menu_prepare(mn), help_prepare(mn, &tk)) :
	               mn,
	mak4_menu_session_present(sh, sc, disp),
	ms = MC("NSScreen", "mainScreen");
	track_fs = pcfg_ok && pcfg.floating && ms ?
	                   mak4_native_fullscreen(mak4_screen_display(ms)) :
	                   0;
	scr = mak4_menu_view_data(v)->screenFrame;
	scr = mak4_empty_rect(scr) ? mak4_frame(ms) : scr;
	rs = fsrc(mak4_menu_view_data(v)->source);
	bs = rs ? rs->slot : CGRectZero;
	eg = rs ? rs->popup : NAN;
	psp = rs ? popup_spacing_clamp(rs->spacing) : 0.0;
	if (mak4_empty_rect(bs)) {
		int fs = pcfg_ok && pcfg.floating ?
		                 track_fs :
		                 (ms ? mak4_native_fullscreen(
					       mak4_screen_display(ms)) :
		                       0);
		struct mak4_panel_config pc =
			pcfg_ok ? pcfg : mak4_surface_config(cfg);
		struct mak4_surface sf = mak4_surface_for(cfg, scr, fs, 1);
		bs = sf.frame;
		if (!isfinite(eg))
			eg = pc.location == MAK4_PANEL_LOCATION_BOTTOM ?
			             CGRectGetMaxY(bs) :
			             CGRectGetMinY(bs);
		if (!rs)
			psp = !fs && pc.floating ?
			              (double)MAK4_PANEL_LARGE_SPACING :
			              0.0;
	}
	if ((sc2 = mak4_screen_for_rect(bs)))
		scr = mak4_frame(sc2);
	tslot = CGRectMake(CGRectGetMinX(e->rect) + bs.origin.x, bs.origin.y,
	                   e->rect.size.width, bs.size.height);
	anc = mak4_popup_slot(tslot, scr, eg, psp);
	tk.on = 1;
	if (tm.pr >= 0) {
		now = mak4_uptime();
		tm.dms = (tm.dl - tm.pr) * 1e3;
		tm.pms = (now - tm.dl) * 1e3;
		tm.tms = (now - tm.pr) * 1e3;
		tm.mms = fmax(tm.tms, tm.mms);
		tm.op++;
		tm.pr = -1;
	}
	mak4_popup_menu_present_anchored(disp, &anc);
}
static CGRect
hframe(id v)
{
	MSrc *s = v ? fsrc(mak4_menu_view_data(v)->source) : 0;
	return s ? s->slot : CGRectZero;
}
static int
axcan(id v, long i)
{
	return mak4_menu_session_selected(v, i) && mak4_menu_session.menu ?
	               (mak4_menu_session_cancel(1), 1) :
	               0;
}
static void
spub(void)
{
	if (sp_pend)
		return;
	sp_pend = 1, dispatch_group_enter(mak4_calls()), mak4_menu_defer(^{
	  sp_pend = 0;
	  if (ins)
		  publish(0, 0);
	  dispatch_group_leave(mak4_calls());
	});
}
static const struct Mak4MenuSessionCalls scalls = {
	track, spub, mak4_native_events_cancel
};
static void
vobs(int d)
{
	obn += d;
}
static void
vpr(id v, long i, double t)
{
	mak4_menu_session_press(v, i, t, &scalls);
}
static void
vop(id v, long i)
{
	mak4_menu_session_open(v, i, &scalls);
}
static const struct Mak4MenuViewCalls vcalls = {
	sched, vobs, mak4_menu_session_selected, hframe, vpr, vop, axcan
};
static id
tsrc(id it, int first)
{
	id sub = MID(it, "submenu"), s;
	if (first && sub &&
	    (mak4_length(
		     (s = MID(MC("NSRunningApplication", "currentApplication"),
		              "localizedName"))) ||
	     mak4_length((s = MID(MC("NSProcessInfo", "processInfo"),
	                          "processName")))))
		return s;
	return sub && mak4_length((s = MID(sub, "title")))   ? s :
	       mak4_length((s = MID(it, "attributedTitle"))) ? s :
	       (s = MID(it, "title"))                        ? s :
	                                                       STR("");
}
static void
build(void)
{
	id it = MID(MID(NSApp, "mainMenu"), "itemArray"), p;
	size_t i, n;
	if (!(p = mak4_menu_model_create(it ? it : MC("NSArray", "array"),
	                                 tsrc, fnt, stx, ht)))
		mak4_raise(NSInternalInconsistencyException,
		           "Cannot build menu model");
	for (i = 0, n = mak4_menu_model_count(p); i < n; i++)
		att += mak4_kind(mak4_menu_model_entry(p, i)->source,
		                 "NSAttributedString");
	ln += n;
	rb++;
	mak4_assign(&mdl, p);
}
static void
publish(int r, int ann)
{
	static const char sk[] =
		"window\0port\0target\0width\0inset\0height\0titles\0open\0";
	MSrc *s;
	const struct Mak4MenuEntry *e;
	id ls = mak4_arr(),
	   sh = r || !mdl ? MC("NSArray", "array") : mak4_arr(), v, b, m;
	char annb[64];
	size_t i, n;
	double w = fmax(1, ceil(MEND())), lh;
	for (i = 0, n = r || !mdl ? 0 : mak4_menu_model_count(mdl); i < n;
	     i++) {
		e = mak4_menu_model_entry(mdl, i);
		mak4_add(sh, mkd("title\0x\0width\0enabled\0",
		                 e->title ? e->title : STR(""),
		                 mak4_number(CGRectGetMinX(e->rect)),
		                 mak4_number(e->rect.size.width),
		                 mak4_boolean(MB(e->item, "isEnabled"))));
	}
	for (i = 0, n = r ? 0 : mak4_count(vs); i < n; i++)
		if ((s = fsrc(mak4_menu_view_data((v = mak4_at(vs, i)))
		                      ->source)))
			lh = mak4_empty_rect(s->slot) ?
			             mak4_frame(v).size.height :
			             s->slot.size.height,
			mak4_add(ls,
			         mkd(sk, mak4_integer(s->id),
			             mak4_remote_own_port(), STR(s->key),
			             mak4_number(w), mak4_number(stx),
			             mak4_number(lh), sh,
			             mak4_integer(
					     mak4_menu_session.view == v ?
						     mak4_menu_session.index :
						     -1)));
	b = mkd("pid\0end\0surfaces\0", mak4_integer(getpid()),
	        mak4_number(r ? -1 : MEND()), ls);
	if (!mak4_eq(pub, (m = mak4_remote_encode(b)))) {
		mak4_assign(&pub, m);
		mak4_remote_publish("menu", m);
	}
	if (ann) {
		snprintf(annb, sizeof(annb), "%d %.2f", (int)getpid(),
		         r ? -1. : MEND());
		mak4_remote_announce(STR(annb));
	}
}
static int
sync_mdl(void)
{
	id its, it;
	const struct Mak4MenuEntry *e;
	size_t i, n = 0, c;
	int cur = mdl != 0;
	for (its = cur ? MID(MID(NSApp, "mainMenu"), "itemArray") : 0, i = 0,
	    c = mak4_count(its);
	     cur && i < c; i++)
		if (!MB((it = mak4_at(its, i)), "isHidden")) {
			e = mak4_menu_model_entry(mdl, n++);
			cur = e && e->item == it &&
			      mak4_eq(e->source, tsrc(it, n == 1));
		}
	if (!(cur = cur && n == mak4_menu_model_count(mdl)))
		build();
	for (i = 0, c = mak4_count(vs); i < c; i++)
		MV1(mak4_at(vs, i), "adopt:", id, mdl);
	return cur;
}
static void
flush(void)
{
	if (fp = 0, ins) {
		publish(0, !sync_mdl() && MB(NSApp, "isActive"));
		RETON();
	}
}
static void
sched(void)
{
	if (!mak4_mainthread())
		return dispatch_group_enter(mak4_calls()),
		       dispatch_async(dispatch_get_main_queue(), ^{
			 sched(), dispatch_group_leave(mak4_calls());
		       });
	if (!fp)
		fp = 1, dispatch_group_enter(mak4_calls()), mak4_menu_defer(^{
		  flush(), dispatch_group_leave(mak4_calls());
		});
}
static size_t
tgts(struct mak4_space_target *f, char *sig)
{
	char *p = sig, *end = sig + sizeof(skey) - 1;
	size_t i, n = mak4_space_targets(0, f, 64);
	int k;
	for (n = n > 64 ? 64 : n, i = 0; i < n; i++, p += k)
		if ((k = snprintf(p, (size_t)(end - p), "%u:%llu;",
		                  (unsigned)f[i].display, ULL f[i].space)) <
		            0 ||
		    k >= end - p)
			break;
	*p = 0;
	return n;
}
static void
vis(int on)
{
	struct mak4_space_target f[64];
	char sig[sizeof(skey)];
	size_t n = tgts(f, sig);
	n &&strcmp(sig, skey) ? layout(f, n, sig) :
	on                    ? (RETON(), publish(0, 1)) :
				(void)0;
}
static void
layout(const struct mak4_space_target *tf, size_t tn, const char *tsig)
{
	struct mak4_space_target buf[64];
	const struct mak4_space_target *f;
	MSrc *nx, *old;
	struct mak4_surface s;
	char key[48];
	id fr = MID(mak4_screens(), "firstObject"), ch = 0, t, pv, v;
	double sz = 14, w;
	size_t i, j, n;
	f = tf ? tf : buf;
	n = tf ? (memcpy(skey, tsig, sizeof(skey)), tn) : tgts(buf, skey);
	if (fr) {
		s = mak4_surface_for(
			cfg, mak4_frame(fr),
			mak4_native_fullscreen(mak4_screen_display(fr)), 1);
		ht = s.thickness;
		stx = CGRectGetMinX(s.content) - CGRectGetMinX(s.frame);
	}
	if ((t = mak4_get(cfg, "fontSize")))
		sz = fmin(32, fmax(8, mak4_double(t)));
	if ((t = mak4_get(cfg, "font")))
		ch = MSG2(id, CLS("NSFont"), "fontWithName:size:", id, t,
		          double, sz);
	ch = ch ? ch :
	          MSG1(id, CLS("NSFont"), "menuBarFontOfSize:", double, sz);
	if (mak4_assign(&fnt, ch), build(), w = fmax(1, ceil(MEND())),
	    !(nx = calloc(n ? n : 1, sizeof(*nx))))
		goto tail;
	for (i = 0; i < n; i++) {
		mak4_space_key(&f[i], key);
		for (old = 0, j = 0; !old && j < sr.n; j++)
			old = !strcmp(sr.v[j].key, key) ? &sr.v[j] : 0;
		old ? (void)(nx[i] = *old) :
		      (void)(nx[i].id = ++sr.next,
		             strlcpy(nx[i].key, key, sizeof(nx[i].key)),
		             nx[i].slot = CGRectNull, nx[i].popup = NAN,
		             nx[i].spacing = 0),
			nx[i].screen = f[i].frame;
	}
	free(sr.v);
	sr.v = nx;
	sr.n = n;
	pv = (id)CFRetain(vs ? vs : mak4_arr());
	mak4_assign(&vs, mak4_arr());
	for (i = 0; i < sr.n; i++) {
		s = mak4_surface_for(cfg, f[i].frame, f[i].fullscreen, 1);
		for (v = 0, j = 0; !v && j < mak4_count(pv); j++)
			v = mak4_menu_view_data(mak4_at(pv, j))->source ==
			                    sr.v[i].id ?
			            mak4_at(pv, j) :
			            0;
		if (v) {
			CFRetain(v);
			MV1(pv, "removeObjectIdenticalTo:", id, v);
			mak4_ar(v);
		} else if (!(v = mak4_menu_view_create(CGRectZero, &vcalls)))
			mak4_raise(NSInternalInconsistencyException,
			           "Cannot create menu view");
		else
			mak4_menu_view_data(v)->source = sr.v[i].id;
		mak4_setframe(v, CGRectMake(0, 0, w, s.frame.size.height));
		mak4_menu_view_data(v)->screenFrame = sr.v[i].screen;
		MV1(v, "adopt:", id, mdl);
		mak4_add(vs, v);
	}
	for (i = 0; i < mak4_count(pv); i++) {
		v = mak4_at(pv, i);
		MV(v, "detach");
		mak4_menu_session_dispose(v);
	}
	CFRelease(pv);
tail:
	if (MB(NSApp, "isActive"))
		RETON();
	publish(0, MB(NSApp, "isActive"));
}
static void (^const rblk)(void) = ^{
  restore(2);
};
static int
ready(void)
{
	return !ins && mak4_menu_session_ready() &&
	       mak4_native_events_remove() && mak4_hook_table_remove(hks, 2) &&
	       mak4_menu_model_clear() && mak4_popup_menu_clear() &&
	       mak4_native_titles_clear();
}
static void
restore(int kc)
{
	id *sl[] = { &vs, &cfg, &mdl, &fnt, &pub, &obs }, v;
	size_t i, cn;
	if (pop_open) {
		pop_open = 0;
		send_popup_state(0, 0);
	}
	mak4_popup_session_set_repost(NULL, NULL);
	mak4_menu_session_teardown();
	if (ins)
		publish(1, 1);
	mak4_native_titles_restore();
	ins = ov = skey[0] = pcfg_ok = track_fs = 0;
	memset(&pcfg, 0, sizeof(pcfg));
	mak4_native_events_remove();
	mak4_hook_table_remove(hks, 2);
	for (i = 0, cn = mak4_count(obs); i + 1 < cn; i += 2)
		MV1(mak4_at(obs, i), "removeObserver:", id,
		    mak4_at(obs, i + 1));
	obn -= cn / 2;
	for (i = 0; i < mak4_count(vs); i++) {
		v = mak4_at(vs, i);
		MV(v, "detach");
		mak4_menu_session_dispose(v);
	}
	for (free(sr.v), memset(&sr, 0, sizeof(sr)), i = 0; i < 6; i++)
		mak4_assign(sl[i], 0);
	if (kc != 1)
		mak4_panel_cache_clear();
	if (mak4_assoc(NSApp, sel_registerName("mak4MenubarBarRetire")) ==
	    (id)rblk)
		mak4_setassoc(NSApp, sel_registerName("mak4MenubarBarRetire"),
		              0);
	if (kc == 2)
		mak4_unload_later((const void *)&mak4_menubar_bar_call, ctl,
		                  mak4_calls(), ready, &pend);
}
static void
mtitle(id o, SEL s, id t)
{
	id m;
	((void (*)(id, SEL, id))hks[0].original)(o, s, t);
	if (ins && NSApp && (m = MID(NSApp, "mainMenu")) &&
	    MID(o, "supermenu") == m)
		sched();
}
static void
mmenu(id o, SEL s, id m)
{
	((void (*)(id, SEL, id))hks[1].original)(o, s, m);
	if (ins && o == NSApp)
		sched();
}
static const struct mak4_hook_desc hkd[2] = {
	{ "NSMenu", "setTitle:", "v24@0:8@16", 0, 1, (IMP)mtitle },
	{ "NSApplication", "setMainMenu:", "v24@0:8@16", 0, 1, (IMP)mmenu },
};
static void
note(int a, id n)
{
	id o = MID(n, "object");
	if (!ins)
		return;
	if (a == 3)
		layout(NULL, 0, NULL),
			!MB(NSApp, "isActive") ? RETON() : (void)0;
	else if (a < 2)
		vis(a ? 1 : MB(NSApp, "isActive"));
	else if (a == 5)
		mak4_assign(&pub, 0),
			MB(NSApp, "isActive") ? (sync_mdl(), vis(1)) : flush();
	else if (a == 7)
		o == MID(NSApp, "mainMenu") ? sched() : (void)0;
	else if (a == 4 || (a == 6 && (mak4_eqs(o, "0") || mak4_eqs(o, "1"))))
		a == 6 && (ov = mak4_eqs(o, "1")) ?
			mak4_menu_session_cancel(0) :
			((!MB(NSApp, "isActive") ? RETON() : (void)0),
			 vis(MB(NSApp, "isActive")));
}
static const char *
run(const char *cmd, const char *arg, char *tx)
{
	static const char nms[] =
		"NSWindowDidEnterFullScreenNotification\0NSWindowDidExitFullS"
		"creenNotification\0NSApplicationDidBecomeActiveNotification\0"
		"NSApplicationDidResignActiveNotification\0NSApplicationDidCha"
		"ngeScreenParametersNotification\0NSWorkspaceActiveSpaceDidCha"
		"ngeNotification\0org.mak4.panel.menu-request\0org.mak4.panel."
		"overview\0NSMenuDidAddItemNotification\0NSMenuDidRemoveItemNo"
		"tification\0NSMenuDidChangeItemNotification\0";
	static const char vfmt[] =
		"%s menu preview %s, sources=%zu, rebuilds=%lu, lines=%lu, "
		"observers=%lu, mouseEvents=%lu, keyEvents=%lu,"
		" integrated=%d, menuEnd=%lld, attributedTitles=%lu, active=%d"
		", overview=%d, managedSpace=%llu, tileSpace=%llu, wallSpace="
		"%llu, nativeTitlesRetired=%d, nativeTitleWindows=%lu, retired"
		"TitleWindows=%lu, blockedTitleCreates=%lu, retiredTitlePublic"
		"ations=%lu, opens=%lu, menuSwitches=%lu, switchShown=%lu, swi"
		"tchEarly=%lu, closesHeld=%lu, openDeliveryMs=%f, openPrepareM"
		"s=%f, openTotalMs=%f, openMaxMs=%f, fullScreen=%d.\n";
	const char *err, *np, *ci = "00000122000", *ai = "00123456777";
	long long sc;
	long ix;
	double pr;
	char tl;
	id v, fr, f, w, mn, pd, *sp, mq,
		cs3[3] = { mak4_nc(), mak4_ws_nc(), mak4_dnc() };
	void (^lv)(void);
	size_t i;
	MSrc *ms;
	struct Mak4NativeEventCounts ev;
	struct Mak4PopupHold h;
	if (pend) {
		if (!mak4_unload_rearm(&pend))
			return EQ("restore") ?
			               "PASS: menu runtime unloading.\n" :
			               "ERROR: menu runtime unloading.\n";
		if (!ctl || !CFMessagePortIsValid(ctl)) {
			mak4_rel((id)ctl);
			ctl = mak4_menu_control_listen(
				(const void *)&mak4_menubar_bar_call,
				mak4_menubar_bar_call);
		}
	}
	if (EQ("remote-open")) {
		if (sscanf(arg, "%lld %ld %lf %c", &sc, &ix, &pr, &tl) != 3)
			return "ERROR: malformed remote-open.\n";
		for (v = 0, i = 0; ins && sc > 0 && sc <= UINT32_MAX && !v &&
		                   i < mak4_count(vs);
		     i++)
			v = mak4_menu_view_data(mak4_at(vs, i))->source ==
			                    (uint32_t)sc ?
			            mak4_at(vs, i) :
			            0;
		if (!v)
			return "ERROR: no such menu source.\n";
		CFRetain(v);
		dispatch_group_enter(mak4_calls());
		if (!((mak4_menu_session.view &&
		       pr < mak4_menu_session.openedAt) ||
		      mak4_menu_session_closed(v, ix, pr)))
			mak4_menu_session.view ==
					v &&mak4_menu_session.index == ix ?
				mak4_menu_session_cancel(1) :
				(tm.pr = pr, tm.dl = mak4_uptime(),
				 MV1(v, "openIndex:", long, ix));
		CFRelease(v);
		dispatch_group_leave(mak4_calls());
		return "PASS: menu opening.\n";
	}
	if (EQ("remote-close")) {
		mak4_menu_session_cancel(1);
		return "PASS: menu closed.\n";
	}
	if (EQ("remote-layout")) {
		if (!mak4_kind((fr = mak4_remote_decode(STR(arg))), "NSArray"))
			return "ERROR: malformed source layout.\n";
		for (i = 0; ins && i < sr.n; i++) {
			sr.v[i].slot = CGRectNull;
			sr.v[i].popup = NAN;
			sr.v[i].spacing = 0;
		}
		for (i = 0; ins && i < mak4_count(fr); i++)
			if (mak4_kind((f = mak4_at(fr, i)), "NSDictionary") &&
			    mak4_kind((w = mak4_get(f, "window")),
			              "NSNumber") &&
			    (sc = mak4_int(w)) > 0 && sc <= UINT32_MAX &&
			    (ms = fsrc((uint32_t)sc))) {
				struct mak4_popup_layout pl;
				mak4_popup_layout_decode(f, &pl);
				if (pl.has_frame) {
					ms->slot = pl.frame;
					ms->popup = pl.edge;
					ms->spacing = pl.spacing;
				}
			}
		return "PASS: source layout applied.\n";
	}
	if (EQ("restore")) {
		if ((lv = (void (^)(void))mak4_assoc(
			     NSApp,
			     sel_registerName("mak4MenubarBarRetire"))) &&
		    lv != rblk)
			lv();
		restore(2);
		snprintf(tx, 2048,
		         "PASS: menu preview removed; native title "
		         "lifecycle restored, "
		         "nativeTitleWindows=%lu.\n",
		         mak4_native_titles_windows());
		return tx;
	}
	if (EQ("set")) {
		pd = mak4_surface_read(mak4_path_join(STR(arg), "bar.json"),
		                       0);
		if ((err = mak4_surface_validate_owner(pd, 1)))
			return err;
		if ((lv = (void (^)(void))mak4_assoc(
			     NSApp,
			     sel_registerName("mak4MenubarBarRetire"))) &&
		    lv != rblk)
			lv();
		if (!mak4_native_titles_admitted(1))
			return "ERROR: native title producer retirement "
			       "unavailable; integrated replacement not "
			       "applied.\n";
		if (restore(1), !mak4_native_titles_start())
			return "ERROR: native title producer retirement "
			       "unavailable; native titles left intact.\n";
		mak4_assign(&cfg, pd);
		pcfg = mak4_surface_config(cfg);
		pcfg_ok = 1;
		mak4_assign(&obs, mak4_arr());
		ins = 1;
		mak4_setassoc(NSApp, sel_registerName("mak4MenubarBarRetire"),
		              (id)rblk);
		mq = MC("NSOperationQueue", "mainQueue");
		for (np = nms, i = 0; i < 11; i++, np += strlen(np) + 1) {
			int a = ai[i] - '0';
			id c = cs3[ci[i] - '0'], nm = STR(np);
			if (i != 6 && i != 7 && (sp = dlsym(RTLD_DEFAULT, np)))
				nm = *sp;
			mak4_add(obs, c),
				mak4_add(obs,
				         mak4_addobs(c, nm, 0, a == 7 ? 0 : mq,
				                     ^(id n) {
						       note(a, n);
						     })),
				obn++;
		}
		mak4_hook_table_install(hks, hkd, 2);
		mak4_menu_input_configure(readin);
		mak4_popup_session_set_repost(on_popup_repost, NULL);
		mak4_menu_session_set_state(on_menu_state, NULL);
		layout(NULL, 0, NULL);
	} else if (!EQ("verify"))
		return "ERROR: unknown menu preview command.\n";
	ev = mak4_native_events_counts();
	h = mak4_popup_hold_status();
	mn = MC("NSScreen", "mainScreen");
	snprintf(tx, 2048, vfmt, ins ? "PASS:" : "ERROR:", ins ? "on" : "off",
	         sr.n, rb, ln, obn, ev.mouse, ev.key, ins, llround(MEND()),
	         att, MB(NSApp, "isActive"), ov, ULL mak4_native_space(),
	         ULL mak4_native_fullscreen_space(mn, "tileSpaceID"),
	         ULL mak4_native_fullscreen_space(mn, "wallSpaceID"),
	         mak4_nt.act, mak4_native_titles_windows(), mak4_nt.ret,
	         mak4_nt.blk, mak4_nt.pub, tm.op, h.switches, h.shown, h.early,
	         h.count, tm.dms, tm.pms, tm.tms, tm.mms,
	         mak4_native_fullscreen(mak4_screen_display(mn)));
	return tx;
}
const char *
mak4_menubar_bar_call(const char *cmd, const char *arg)
{
	char tx[2048], *tp = tx;
	__block const char *r;
	void (^b)(void) = ^{
	  void *p = objc_autoreleasePoolPush();
	  r = run(cmd, arg ? arg : "", tp), objc_autoreleasePoolPop(p);
	};
	return mak4_mainthread() ? b() :
	                           dispatch_sync(dispatch_get_main_queue(), b),
	       mak4_command_reply("bar", r);
}
__attribute__((constructor)) static void
listen(void)
{
	ctl = mak4_menu_control_listen((const void *)&listen,
	                               mak4_menubar_bar_call);
}
