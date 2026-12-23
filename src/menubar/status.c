/* Status item owner capture, layout publication, IPC and resident unload. */
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <IOSurface/IOSurface.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <mach-o/getsect.h>
#include <mach-o/loader.h>
#include <mach/mach.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "../inject/calls.h"
#include "../inject/unload.h"
#include "../objc-hook.h"
#include "../objc.h"
#include "../panel/tray-grid.h"
#include "../util.h"
#include "arm64-match.h"
#include "image-uuid.h"
#include "menubar-ipc.h"
#include "menubar-items.h"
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
#include "status-menus.h"
#include "status-model.h"
#include "status-order.h"
#include "status-pixels.h"
#include "status-render.h"
#include "status-transport.h"
#include "status-windows.h"
#include "surface.h"
#include "work-area.h"
#include "status-internal.h"

#define STRINGIFY(a) #a
#define STRINGIFY_VALUE(a) STRINGIFY(a)
#define STATUS_CLASS_NAME STRINGIFY_VALUE(MKD_STATUS_CLASS)

static void unhost(id, int);
static void schedpx(void);
static void stop_dyn_tmr(void);
static void stop_sc_tmr(void);

enum {
	ST_SLEEP_SYS = 1U << 0,
	ST_SLEEP_SCR = 1U << 1,
	ST_SLEEP_SESS = 1U << 2,
	ST_SLEEP_LOCK = 1U << 3,
	ST_SC_MAX_POLLS = 20
};

static int
st_sleeping(void)
{
	return mkd_st.sleep_mask != 0;
}

static int
st_all_displays_asleep(void)
{
	CGDirectDisplayID ids[16];
	uint32_t i, n = 0;

	if (CGGetOnlineDisplayList(16, ids, &n) != kCGErrorSuccess || !n)
		return 0;
	for (i = 0; i < n; i++)
		if (!CGDisplayIsAsleep(ids[i]))
			return 0;
	return 1;
}

static void
st_sleep_set(unsigned bit, int on)
{
	unsigned prev;
	int was, now;

	if (!mkd_mainthread()) {
		dispatch_group_enter(mkd_calls());
		dispatch_async(dispatch_get_main_queue(), ^{
		  st_sleep_set(bit, on);
		  dispatch_group_leave(mkd_calls());
		});
		return;
	}
	prev = mkd_st.sleep_mask;
	was = prev != 0;
	if (on) {
		mkd_st.sleep_mask |= bit;
	} else {
		mkd_st.sleep_mask &= ~bit;
		if (bit == ST_SLEEP_SYS && (prev & ST_SLEEP_SYS) &&
		    (mkd_st.sleep_mask & ST_SLEEP_SCR) &&
		    !st_all_displays_asleep())
			mkd_st.sleep_mask &= ~ST_SLEEP_SCR;
	}
	now = mkd_st.sleep_mask != 0;
	if (!was && now) {
		stop_dyn_tmr();
		stop_sc_tmr();
	} else if (was && !now && mkd_st.inst && !mkd_st.role) {
		mkd_st.sdirty = 1;
		mkd_st.sleep_dirty = 0;
		schedlay();
	}
}

struct mkd_status_state mkd_st = {
	.hbtns = 1,
	.pflt = 1,
	.ploc = MKD_PANEL_LOCATION_TOP,
	.pright = -1,
	.awid = -1,
	.mst = "off",
};

const char *
mkd_status_class_name(void)
{
	return STATUS_CLASS_NAME;
}

static void listen(void);
static void retire(void);
static void (^const retblk)(void) = ^{
  retire();
};

static void
sdirty_cb(void)
{
	mkd_st.sdirty = 1;
	schedlay();
}
int
is_sub(Class a, Class b)
{
	for (; a && b; a = class_getSuperclass(a))
		if (a == b)
			return 1;
	return 0;
}
int
flag_or(id o, SEL sl, int fb)
{
	Method m = o ? class_getInstanceMethod(object_getClass(o), sl) : NULL;
	return m && EQ(method_getTypeEncoding(m), "B16@0:8") ?
	               ((BOOL (*)(id, SEL))objc_msgSend)(o, sl) :
	               fb;
}
id
fmt(const char *f, ...)
{
	char b[512];
	va_list ap;
	va_start(ap, f);
	vsnprintf(b, sizeof(b), f, ap);
	va_end(ap);
	return STR(b);
}
static int
vec_grow(void **p, size_t *cap, size_t n, size_t esz)
{
	size_t nc;
	void *nr;
	if (n < *cap)
		return 1;
	nc = *cap ? *cap * 2 : 16;
	if (!(nr = realloc(*p, nc * esz)))
		return 0;
	*p = nr;
	*cap = nc;
	return 1;
}
id
sscr(id e)
{
	id sc = mkd_screen_for_rect(DT(e)->pslot);
	if (!sc && DT(e)->orig)
		sc = MID(DT(e)->orig, "screen");
	return sc ? sc : MC("NSScreen", "mainScreen");
}
struct mkd_popup_anchor
entry_anchor(id e)
{
	struct entry *d = DT(e);
	struct mkd_popup_anchor anc;
	CGRect sl;
	CGRect scr = mkd_frame(sscr(e));

	if ((d->ap || vstr(CTRL(d), MKD_SEL("mkdTrayApplet"))) &&
	    !mkd_empty_rect(scr)) {
		sl = !mkd_empty_rect(d->tray_frame) ?
		             d->tray_frame :
		             (!mkd_empty_rect(d->pslot) ?
		                      d->pslot :
		                      (d->orig ? mkd_frame(d->orig) : scr));
		anc = mkd_popup_slot(sl, scr, d->pedge, d->psp);
		anc.slot.origin.x = scr.origin.x;
		anc.slot.size.width = scr.size.width;
		anc.align = MKD_POPUP_ALIGN_RIGHT;
		return anc;
	}
	sl = !mkd_empty_rect(d->pslot) ?
	             d->pslot :
	             (d->orig ? mkd_frame(d->orig) : CGRectZero);
	return mkd_popup_slot(sl, scr, d->pedge, d->psp);
}
void
send_popup_msg(id msg, int save, int drop)
{
	if (!msg)
		return;
	CFRetain(msg);
	if ((mkd_status_pubmsg("popup", msg) || !save || drop ||
	     !mkd_st.inst) &&
	    save && mkd_st.ppop_msg == msg)
		mkd_assign((&mkd_st.ppop_msg), 0);
	CFRelease(msg);
}
#define flush_popup_state(f) send_popup_msg(mkd_st.ppop_msg, 1, (f))
void
emit_popup_state(uint64_t idv, int open)
{
	id bd, msg;
	if (!mkd_st.inst && open)
		return;
	bd = mkd_dict();
	mkd_put(bd, "pid", mkd_integer(getpid()));
	mkd_put(bd, "kind", STR("tray"));
	mkd_put(bd, "id", mkd_u64(idv));
	mkd_put(bd, "open", mkd_integer(open ? 1 : 0));
	mkd_put(bd, "port", mkd_remote_own_port());
	if ((msg = mkd_remote_encode(bd))) {
		mkd_assign((&mkd_st.ppop_msg), msg);
		send_popup_msg(msg, 1, !mkd_st.inst);
	}
}
void
mod_pop_close(id w, int emit)
{
	id item = mkd_assoc(w, &mkd_st.popkey);
	uint64_t idv;

	if (!item)
		return;
	idv = mkd_u64v(item);
	mkd_setassoc(w, &mkd_st.popkey, nil);
	if (emit)
		emit_popup_state(idv, 0);
}
void
clear_pentry(id e)
{
	if (e && mkd_ar(objc_loadWeakRetained(&mkd_st.pentry)) == e)
		objc_storeWeak(&mkd_st.pentry, 0);
}
void
rl_run(void (^blk)(void))
{
	dispatch_group_enter(mkd_calls());
	CFRunLoopPerformBlock(CFRunLoopGetMain(), kCFRunLoopCommonModes, ^{
	  blk(), dispatch_group_leave(mkd_calls());
	});
	CFRunLoopWakeUp(CFRunLoopGetMain());
}
static id
tray_msg(id sfs)
{
	id bd = mkd_dict();
	mkd_put(bd, "pid", mkd_integer(getpid()));
	mkd_put(bd, "surfaces", sfs);
	return mkd_remote_encode(bd);
}
Class
mk_cls(Class *sl, const char *sup, const char *pfx, size_t iv,
       const struct mkd_method_desc *sp, size_t n, ptrdiff_t *off)
{
	char nm[64];
	if (!*sl) {
		snprintf(nm, sizeof(nm), "%s_%p", pfx, (const void *)sl);
		*sl = mkd_define_class(sup, nm, iv, sp, n, off);
	}
	return *sl;
}
long
ewinnum(id e)
{
	long w = mkd_winnum(DT(e)->orig);
	return w > 0 ? w : 0;
}
static uint64_t
eseq(id e)
{
	struct entry *d = DT(e);
	if (!d->seq)
		d->seq = mkd_status_order_key(eitem(e), (uint64_t)ewinnum(e),
		                              d->id);
	return d->seq;
}
static void
e_dealloc(id e, SEL s)
{
	struct entry *d = DT(e);
	mkd_status_canvas_clear(&d->cvs);
	DS(&d->px_s);
	DS(&d->rel_s);
	objc_storeWeak((id *)&d->item, 0);
	mkd_weak_release(d->wk);
	mkd_assign(&d->orig, 0);
	mkd_assign(&d->root, 0);
	mkd_assign(&d->scene, 0);
	mkd_assign(&d->reps, 0);
	mkd_assign(&d->np, 0);
	mkd_assign(&d->ncs, 0);
	mkd_assign(&d->btn, 0);
	mkd_assign(&d->obs, 0);
	mkd_assign(&d->bh, 0);
	mkd_assign(&d->sap, 0);
	mkd_assign(&d->ax_dict, 0);
	if (d->genv)
		MV1(d->genv, "setWindow:", id, nil);
	mkd_assign(&d->genv, 0);
	mkd_assign(&d->ghost, 0);
	*d = (struct entry){ 0 };
	MSUPER(void, e, objc_getClass("NSObject"), s);
	mkd_st.e_live--;
}
static id
e_new(void)
{
	static const struct mkd_method_desc sp[] = {
		{ "dealloc", (IMP)e_dealloc, NULL },
	};
	id e;
	if (!mk_cls(&mkd_st.e_cls, "NSObject", "MKDStatusEntry",
	            sizeof(struct entry), sp, LEN(sp), &mkd_st.e_off) ||
	    !(e = MID((id)mkd_st.e_cls, "alloc")))
		return 0;
	return mkd_st.e_live++,
	       (e = MID(e, "init")) ? (DT(e)->pedge = NAN, mkd_ar(e)) : 0;
}
id
eby(int m, id o, uint64_t idv)
{
	unsigned long i, n;
	if (m != EB_ID && !o)
		return 0;
	n = mkd_count(mkd_st.ents);
	for (i = 0; i < n; i++) {
		id e = mkd_at(mkd_st.ents, i);
		struct entry *d = DT(e);
		switch (m) {
		case EB_BTN:
			if (d->btn == o && d->rast)
				return e;
			break;
		case EB_IT: {
			id it = objc_loadWeakRetained((id *)&d->item);
			int hit = it == o;
			mkd_rel(it);
			if (hit)
				return e;
			break;
		}
		case EB_WN:
			if (d->orig == o)
				return e;
			break;
		case EB_ID:
			if (IDV(e) == idv)
				return e;
			break;
		case EB_CELL:
			if (d->btn && MID(d->btn, "cell") == o)
				return e;
			break;
		}
	}
	return 0;
}
void
setcev(id ev)
{
	static int checked, ok;
	SEL s = MKD_SEL("_setCurrentEvent:");

	if (!checked) {
		Method m = class_getInstanceMethod(
			objc_getClass("NSApplication"), s);
		ok = m && EQ(method_getTypeEncoding(m), "v24@0:8@16");
		checked = 1;
	}
	if (ok)
		((void (*)(id, SEL, id))objc_msgSend)(NSApp, s, ev);
}
static Ivar aiv_iv;
static int
isrep(id it)
{
	if (!aiv_iv)
		aiv_iv = class_getInstanceVariable(
			objc_getClass("NSStatusItem"), "_activeItem");
	return mkd_kind(it, "NSStatusItem") &&
	       ((aiv_iv && object_getIvar(it, aiv_iv)) ||
	        IS(it, objc_getClass("NSStatusItemReplicant")));
}
static id
logitem(id it)
{
	unsigned d;
	for (d = 0; it && isrep(it) && d < 8; ++d) {
		id p = aiv_iv ? object_getIvar(it, aiv_iv) : nil;
		if (!p)
			p = mkd_obj_getter(it, "parentItem");
		if (!mkd_kind(p, "NSStatusItem") || p == it)
			return 0;
		it = p;
	}
	return isrep(it) ? 0 : it;
}
CGRect
dslot(id e)
{
	struct entry *d = DT(e);
	CGRect sl = d->pslot;
	if (!mkd_empty_rect(sl)) {
		sl.origin.x += d->dorg.x;
		sl.size.width = mkd_bounds(d->root).size.width;
	}
	return sl;
}
static void
rt_reg(id rt, id e)
{
	size_t i;
	if (!rt || !e)
		return;
	for (i = 0; i < mkd_st.nrt; i++)
		if (mkd_st.rts[i].v == rt) {
			mkd_st.rts[i].e = e;
			return;
		}
	if (vec_grow((void **)&mkd_st.rts, &mkd_st.crt, mkd_st.nrt, sizeof(*mkd_st.rts)))
		mkd_st.rts[mkd_st.nrt++] = (struct rt_rec){ rt, e };
}
id
rowner(id v)
{
	size_t i;
	if (!mkd_st.inst || !mkd_st.nrt)
		return 0;
	for (; v; v = MID(v, "superview"))
		for (i = 0; i < mkd_st.nrt; i++)
			if (mkd_st.rts[i].v == v)
				return mkd_st.rts[i].e;
	return 0;
}
static id
v_ent_win(id v, id w)
{
	if (!mkd_st.inst || !v || !mkd_st.nrt)
		return 0;
	if (w && !mkd_status_model_context(w))
		return 0;
	return rowner(v);
}
id
v_ent(id v)
{
	if (!mkd_st.inst || !v || !mkd_st.nrt)
		return 0;
	return v_ent_win(v, MID(v, "window"));
}
static void
vmark(id v)
{
	id e;
	struct entry *d;

	if (!mkd_st.inst || !v || !mkd_st.nrt || mkd_st.rndr)
		return;
	if (st_sleeping()) {
		mkd_st.sleep_dirty = 1;
		return;
	}
	e = v_ent(v);
	d = e ? DT(e) : NULL;
	if (d && (!d->pdr || d->dyn) && (!d->dirty || d->pbd)) {
		d->dirty = YES;
		if (!d->btn && !d->dyn && d->rast && d->pbd && !d->pdr &&
		    !d->scene)
			schedpx();
		else
			schedlay();
	}
}
static void
v_nd(id s, SEL c, BOOL v)
{
	((void (*)(id, SEL, BOOL))mkd_st.sths[SH_ND].original)(s, c, v);
	if (v)
		vmark(s);
}
static void
v_ndr(id s, SEL c, CGRect r)
{
	((void (*)(id, SEL, CGRect))mkd_st.sths[SH_NDR].original)(s, c, r), vmark(s);
}
static int
vscr(id s)
{
	id w;

	if (mkd_st.rndr || !mkd_st.nrt)
		return 0;
	w = MID(s, "window");
	return !w || ML(w, "windowNumber") == -1 || v_ent_win(s, w) != 0;
}
static void
v_lock(id s, SEL c)
{
	id gc = CLS("NSGraphicsContext");
	if (!vscr(s))
		return ((void (*)(id, SEL))mkd_st.sths[SH_LF].original)(s, c);
	if (!mkd_st.sctx) {
		CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
		mkd_st.sctx = CGBitmapContextCreate(
			NULL, 1, 1, 8, 4, cs,
			kCGImageAlphaPremultipliedFirst |
				kCGBitmapByteOrder32Little);
		CGColorSpaceRelease(cs);
	}
	MV(gc, "saveGraphicsState");
	if (mkd_st.sctx) {
		CGContextSaveGState(mkd_st.sctx);
		MV1(gc, "setCurrentContext:", id,
		    MSG2(id, gc, "graphicsContextWithCGContext:flipped:",
		         CGContextRef, mkd_st.sctx, BOOL, MB(s, "isFlipped")));
	}
}
static void
v_unlock(id s, SEL c)
{
	if (!vscr(s))
		return ((void (*)(id, SEL))mkd_st.sths[SH_UF].original)(s, c);
	if (mkd_st.sctx)
		CGContextRestoreGState(mkd_st.sctx);
	MV(CLS("NSGraphicsContext"), "restoreGraphicsState");
}
#define BOOLIMP(f, v)                         \
        BOOL f(id a, SEL s)                   \
        {                                     \
                return (void)a, (void)s, (v); \
        }
BOOLIMP(v_yes, YES)
BOOLIMP(v_no, NO)
void
v_agone(id a, SEL s)
{
	MSUPER(void, a, objc_getClass("NSWindow"), s), mkd_st.a_live--;
}
static int
beslot(id e, struct mkd_banner_slot *o)
{
	struct entry *d = DT(e);
	if (mkd_empty_rect(d->pslot))
		return 0;
	return *o = (struct mkd_banner_slot){ d->pslot.origin.x,
	                                       d->pslot.origin.y,
	                                       d->pslot.size.width,
	                                       d->pslot.size.height,
	                                       d->pedge,
	                                       d->psp,
	                                       1 },
	       1;
}
static int
blocal(void *w, struct mkd_banner_slot *o)
{
	id it = mkd_ivar_obj(mkd_ivar_obj(w, "controller"), "statusItem"),
	   sc = mkd_ivar_obj(it, "_sceneIdentifier"), e;
	unsigned long i, n;
	for (i = 0, n = mkd_count(mkd_st.ents); i < n; i++) {
		e = mkd_at(mkd_st.ents, i);
		if ((it && eitem(e) == it) ||
		    (sc && DT(e)->scene && mkd_eq(DT(e)->scene, sc)))
			return beslot(e, o);
	}
	return 0;
}
static void
bwalk(mkd_banner_emit_fn emit, void *ctx)
{
	unsigned long i, n;
	id e, it, au, sc, ap;
	struct entry *d;
	struct mkd_banner_slot sl;
	for (i = 0, n = mkd_count(mkd_st.ents); i < n; i++) {
		if (!beslot((e = mkd_at(mkd_st.ents, i)), &sl))
			continue;
		d = DT(e), it = eitem(e),
		au = it ? MID(it, "autosaveName") : 0;
		sc = d->scene ? d->scene :
		                mkd_ivar_obj(it, "_sceneIdentifier");
		ap = d->ap ? 0 : vstr(CTRL(d), MKD_SEL("mkdTrayApplet"));
		emit(d->ap ? d->ap : (ap ? mkd_utf8(ap) : NULL),
		     sc ? mkd_utf8(sc) : NULL,
		     au && mkd_length(au) ? mkd_utf8(au) : NULL, &sl, ctx);
	}
}
static void
bpub(const char *json)
{
	if (json && *json)
		mkd_status_pubmsg("banner-slots", STR(json));
}
static id
vtree(id v, unsigned d, unsigned *rem)
{
	id ks, ss, t;
	unsigned long i, n;
	if (!v || !*rem)
		return MC("NSDictionary", "dictionary");
	--*rem;
	ks = mkd_arr();
	ss = MID(v, "subviews");
	for (i = 0, n = mkd_count(ss); d < 6 && i < n && *rem; i++)
		mkd_add(ks, vtree(mkd_at(ss, i), d + 1, rem));
	t = mkd_dict();
	mkd_put(t, "class", STR(object_getClassName(v)));
	mkd_put(t, "frame", NSStringFromRect(mkd_frame(v)));
	mkd_put(t, "children", ks);
	mkd_put(t, "truncated", mkd_boolean(mkd_count(ks) < n));
	return t;
}
static char *
inv(void)
{
	id ws = mkd_arr(), ids = mkd_arr(), aws = MID(NSApp, "windows");
	id w, btn, it, rt, rc, idt, lg, rep, js, tx, e, v;
	Class wc = objc_getClass(SBW);
	unsigned long i, n, tot, ic;
	unsigned rem;
	int std;
	char *res;
	for (i = 0, n = mkd_count(aws); i < n; i++) {
		if (!IS((w = mkd_at(aws, i)), wc))
			continue;
		btn = 0;
		it = mkd_obj_getter(w, "statusItem");
		std = natitem(w, &btn, 0) != 0;
		rt = MID(w, "contentView");
		if ((e = eby(EB_WN, w, 0))) {
			rt = DT(e)->root;
			std = DT(e)->btn != 0;
			it = eitem(e);
		}
		rem = 128;
		rc = mkd_dict();
		mkd_put(rc, "windowClass", STR(object_getClassName(w)));
		mkd_put(rc, "visible", mkd_boolean(MB(w, "isVisible")));
		mkd_put(rc, "standard", mkd_boolean(std));
		mkd_put(rc, "viewTree", vtree(rt, 0, &rem));
		if (mkd_kind(it, SIT)) {
			lg = logitem(it);
			idt = mkd_dict();
			mkd_put(idt, "window",
			         mkd_integer(ML(w, "windowNumber")));
			mkd_put(idt, "class", STR(object_getClassName(it)));
			mkd_put(idt, "replica", mkd_boolean(isrep(it)));
			mkd_put(idt, "logicalName",
			         ((lg ? MID(lg, "autosaveName") : 0) ?
			                  (lg ? MID(lg, "autosaveName") : 0) :
			                  STR("")));
			mkd_add(ids, idt);
			mkd_put(rc, "autosaveName",
			         (MID(it, "autosaveName") ?
			                  MID(it, "autosaveName") :
			                  STR("")));
			mkd_put(rc, "hasMenu",
			         mkd_boolean(MID(it, "menu") != 0));
			v = MID(it, "view");
			mkd_put(rc, "customViewClass",
			         ((v ? STR(object_getClassName(v)) : 0) ?
			                  (v ? STR(object_getClassName(v)) :
			                       0) :
			                  STR("")));
		}
		mkd_add(ws, rc);
	}
	tot = mkd_count(ws);
	ic = mkd_count(ids);
	rep = mkd_dict();
	mkd_put(rep, "windows", ws);
	mkd_put(rep, "logicalItems", ids);
	for (;;) {
		mkd_put(rep, "omittedWindows",
		         mkd_integer((long)(tot - mkd_count(ws))));
		mkd_put(rep, "omittedLogicalItems",
		         mkd_integer((long)(ic - mkd_count(ids))));
		if (!(js = mkd_json_encode(rep, 2UL)) ||
		    mkd_length(js) <= 3800)
			break;
		if (mkd_count(ws) || mkd_count(ids))
			MV(mkd_count(ws) ? ws : ids, "removeLastObject");
		else
			break;
	}
	tx = js ? mkd_ar(MSG2(id, MC("NSString", "alloc"),
	                       "initWithData:encoding:", id, js, unsigned long,
	                       4UL)) :
	          0;
	return asprintf(
		       &res,
		       "PASS: native status inventory; views unchanged.\n%s\n",
		       tx ? mkd_utf8(tx) : "{}") < 0 ?
	               NULL :
	               res;
}
id
mkd_st_obs_add(id ctr, id nm, id obj, id q, void (^cb)(id))
{
	id tk;

	if (!ctr)
		return nil;
	tk = mkd_addobs(ctr, nm, obj, q, cb);
	if (!tk)
		return nil;
	if (!mkd_st.obs_all)
		mkd_assign(&mkd_st.obs_all,
		           MC("NSMapTable", "strongToStrongObjectsMapTable"));
	if (mkd_st.obs_all)
		mkd_set(mkd_st.obs_all, tk, ctr);
	++mkd_st.nobs;
	return tk;
}
void
mkd_st_obs_del(id ctr, id tk)
{
	id c;

	if (!tk || !mkd_st.obs_all)
		return;
	c = MSG1(id, mkd_st.obs_all, "objectForKey:", id, tk);
	if (!c)
		return;
	MV1(ctr ? ctr : c, "removeObserver:", id, tk);
	mkd_del(mkd_st.obs_all, tk);
	if (mkd_st.nobs)
		--mkd_st.nobs;
}
void
mkd_st_obs_drain(void)
{
	id ks;
	unsigned long i, n;

	if (!mkd_st.obs_all)
		return;
	ks = mkd_map_keys(mkd_st.obs_all);
	for (i = 0, n = mkd_count(ks); i < n; i++)
		mkd_st_obs_del(nil, mkd_at(ks, i));
	mkd_assign(&mkd_st.obs_all, 0);
}
static void
addobs(id *ps, id ctr, id nm, id obj, id q, void (^cb)(id))
{
	id tk = mkd_st_obs_add(ctr, nm, obj, q, cb);
	if (!tk)
		return;
	if (!*ps)
		*ps = MC("NSMutableArray", "new");
	mkd_add(*ps, ctr);
	mkd_add(*ps, tk);
}
static void
notify_sdirty(id *ps, id ctr, id nm, id obj)
{
	addobs(ps, ctr, nm, obj, 0, ^(id n) {
	  (void)n;
	  if (mkd_st.inst)
		  sdirty_cb();
	});
}
static void
rmpairs(id *ps)
{
	unsigned long i, n = mkd_count(*ps);
	for (i = 0; i + 1 < n; i += 2)
		mkd_st_obs_del(mkd_at((*ps), i), mkd_at((*ps), (i + 1)));
	mkd_assign(ps, 0);
}
static void
watch(id e, id nm, id obj, void (^cb)(void))
{
	struct entry *d = DT(e);
	struct mkd_weak *w;
	void (^cp)(void) = (void (^)(void))MID((id)cb, "copy");
	if (!d->wk && !(d->wk = mkd_weak_new(e))) {
		mkd_rel((id)cp);
		return;
	}
	w = d->wk;
	addobs(&d->obs, mkd_nc(), nm, obj, 0, ^(id n) {
	  id s = mkd_weak_load(w);
	  (void)n;
	  if (mkd_st.inst && s && mkd_has(mkd_st.ents, s))
		  cp();
	  mkd_rel(s);
	});
	mkd_rel((id)cp);
}
static void
reg_ent(id e, id w)
{
	id ns[3] = { NSWindowDidMoveNotification,
	             NSWindowDidResizeNotification,
	             NSWindowDidChangeScreenNotification };
	id rt = DT(e)->root;
	int i;
	MV1(rt, "setPostsFrameChangedNotifications:", BOOL, YES);
	mkd_setassoc(rt, MKD_SEL("mkdWindowlessTray"), mkd_boolean(1));
	rt_reg(rt, e);
	mkd_add(mkd_st.ents, e);
	watch(e, NSViewFrameDidChangeNotification, rt, ^{
	  if (!mkd_st.laying)
		  schedlay();
	});
	for (i = 0; w && i < 3; i++)
		watch(e, ns[i], w, ^{
		  schedlay();
		});
}
static int
restr(void)
{
	return !mkd_status_transport_available(
		mkd_st.pxtr, mkd_utf8(mkd_remote_own_port()),
		mkd_utf8(
			mkd_remote_channel("org.makde.panel.status-pixels")));
}
static void
scwins(id rs, int ret)
{
	unsigned long i, n;
	for (i = 0, n = mkd_count(rs); i < n; i++)
		(ret ? mkd_status_scene_retire_window :
		       mkd_status_scene_restore_window)(mkd_at(rs, i));
}
static void
sc_swap(id *slot, id rs)
{
	unsigned long i, n;
	for (i = 0, n = mkd_count(*slot); i < n; i++)
		if (!mkd_has(rs, mkd_at((*slot), i)))
			mkd_status_scene_restore_window(mkd_at((*slot), i));
	mkd_assign(slot, rs);
	scwins(rs, 1);
}
static void *
find_clock_singleton(Class cc, const struct mach_header_64 *hdr)
{
	const uint32_t *txt;
	uint8_t *dat;
	unsigned long tsz = 0, dsz = 0;
	size_t n, i, j;
	uintptr_t dlo, dhi;
	if (!hdr || hdr->magic != MH_MAGIC_64 ||
	    !(txt = (const uint32_t *)getsectiondata(hdr, "__TEXT", "__text",
	                                             &tsz)) ||
	    tsz < 7 * sizeof(uint32_t) ||
	    !(dat = getsegmentdata(hdr, "__DATA", &dsz)) ||
	    dsz < sizeof(void *))
		return NULL;
	dlo = (uintptr_t)dat;
	dhi = dlo + dsz;
	n = tsz / sizeof(uint32_t);
	for (i = 0; i + 7 <= n; i++) {
		if (txt[i] != 0xb9403001u || txt[i + 1] != 0x79406802u ||
		    (txt[i + 2] & 0xfc000000u) != 0x94000000u ||
		    txt[i + 3] != 0xaa0003f4u)
			continue;
		for (j = 4; j <= 7 && i + j + 1 < n; j++) {
			unsigned rt = 31;
			uintptr_t slot =
				mkd_arm64_adrp_str64(txt + i + j, &rt);
			void *cand;
			if ((rt != 0u && rt != 20u) || (slot & 7u) ||
			    slot < dlo || slot + sizeof(void *) > dhi)
				continue;
			cand = *(void *const *)slot;
			if (ALGN(cand) && malloc_size(cand) >= sizeof(void *) &&
			    object_getClass((id)cand) == cc)
				return cand;
		}
	}
	return NULL;
}
static void
suspclk(void)
{
	static const char cc_pfx[] =
		"/System/Library/CoreServices/ControlCenter.app/";
	Class cc, tc;
	Dl_info di;
	void *clk;
	Ivar iv;
	ptrdiff_t off;
	dispatch_source_t tmr;
	const char *cn;
	if (mkd_st.clk_susp ||
	    !(cc = objc_getClass("_TtC16ControlCenterApp15ClockController")) ||
	    !mkd_symbol_in_image((const void *)cc, cc_pfx) ||
	    !dladdr((const void *)cc, &di) || !di.dli_fbase)
		return;
	if (!(clk = find_clock_singleton(
		      cc, (const struct mach_header_64 *)di.dli_fbase)))
		return;
	iv = class_getInstanceVariable(cc, "timer");
	if (iv)
		off = ivar_getOffset(iv);
	else if (mkd_symbol_uuid((const void *)cc, cc_uuid))
		off = *(const ptrdiff_t *)((const char *)di.dli_fbase +
		                           0x8d86b0);
	else
		return;
	if (off <= 0 || (size_t)off + sizeof(void *) > malloc_size(clk) ||
	    !(tmr = *(dispatch_source_t *)((char *)clk + off)) || !ALGN(tmr) ||
	    !(tc = object_getClass((id)tmr)) || !(cn = class_getName(tc)) ||
	    strncmp(cn, "OS_dispatch_source", 18))
		return;
	dispatch_retain(tmr);
	dispatch_suspend(tmr);
	mkd_st.clk_tmr = tmr;
	mkd_st.clk_susp = 1;
}
static struct irec *
inert_push(int clk)
{
	struct irec *nr =
		realloc(mkd_st.inerts, (mkd_st.ninerts + 1) * sizeof(*nr));
	if (!nr)
		return NULL;
	mkd_st.inerts = nr;
	mkd_st.inerts[mkd_st.ninerts] = (struct irec){ .clk = clk };
	return &mkd_st.inerts[mkd_st.ninerts++];
}
static void
iscene(id nm, id rs, int clk)
{
	size_t i;
	struct irec *r;
	for (i = 0; i < mkd_st.ninerts; i++)
		if (mkd_st.inerts[i].scene &&
		    mkd_eq(mkd_st.inerts[i].scene, nm))
			return sc_swap(&mkd_st.inerts[i].wins, rs);
	if (!(r = inert_push(clk)))
		return;
	mkd_assign((&r->scene), nm);
	sc_swap(&r->wins, rs);
	if (clk)
		suspclk();
}
static void
irestore(void)
{
	size_t i;
	if (mkd_st.clk_susp && mkd_st.clk_tmr) {
		dispatch_resume(mkd_st.clk_tmr);
		dispatch_release(mkd_st.clk_tmr);
		mkd_st.clk_tmr = NULL;
		mkd_st.clk_susp = 0;
		if (NSSystemClockDidChangeNotification)
			MSG3(void, mkd_nc(),
			     "postNotificationName:object:userInfo:", id,
			     NSSystemClockDidChangeNotification, id, nil, id,
			     nil);
	}
	for (i = 0; i < mkd_st.ninerts; i++) {
		struct irec *r = &mkd_st.inerts[i];
		if (r->item) {
			mkd_status_registration_restore(r->item);
			mkd_status_lifecycle_active(r->item);
		}
		if (r->wins)
			scwins(r->wins, 0);
		mkd_rel(r->scene);
		mkd_rel(r->wins);
		mkd_rel(r->win);
		mkd_rel(r->item);
	}
	free(mkd_st.inerts);
	mkd_st.inerts = NULL;
	mkd_st.ninerts = 0;
}
static id
init_ent(id it, id rt, id btn, Class px)
{
	id e = e_new(), cell;
	struct entry *d;
	if (!e)
		mkd_raise(STR("NSMallocException"),
		           "Cannot create status entry");
	d = DT(e);
	objc_storeWeak((id *)&d->item, it);
	mkd_assign((&d->root), rt);
	mkd_assign((&d->btn), btn);
	mkd_assign((&d->sap), MID(rt, "appearance"));
	d->sfrm = mkd_frame(rt);
	d->smsk = MSG(unsigned long, rt, "autoresizingMask");
	d->spost = MB(rt, "postsFrameChangedNotifications");
	d->str = MB(rt, "translatesAutoresizingMaskIntoConstraints");
	d->rast = d->dirty = YES;
	if (btn) {
		d->bcls = object_getClass(btn),
		d->px = px ? px : mkproxy(d->bcls, 0);
		cell = MID(btn, "cell"),
		d->ccls = cell ? object_getClass(cell) : Nil;
		d->cpx = cell ? mkproxy(d->ccls, 1) : Nil;
		if (d->px)
			object_setClass(btn, d->px);
		if (d->cpx)
			object_setClass(cell, d->cpx);
	}
	return e;
}
static void
hitem(id w, id it, id rt, id btn, Class px, int wind)
{
	id e = init_ent(it, rt, btn, px), fr, cs = mkd_arr(), ls, an, c, ap;
	struct entry *d = DT(e);
	unsigned long i, n;
	mkd_assign((&d->orig), w);
	eseq(e);
	CFRetain(rt);
	fr = btn || wind ? MID(rt, "superview") : rt;
	mkd_assign((&d->np), MID(rt, "superview"));
	for (an = fr; an; an = MID(an, "superview"))
		for (ls = MID(an, "constraints"), i = 0, n = mkd_count(ls);
		     i < n; i++)
			if (MID((c = mkd_at(ls, i)), "firstItem") == rt ||
			    MID(c, "secondItem") == rt)
				mkd_add(cs, c);
	mkd_assign((&d->ncs), cs);
	MV1(CLS("NSLayoutConstraint"), "deactivateConstraints:", id, cs);
	ap = btn ? MID(rt, "effectiveAppearance") : 0;
	{
		void *nr = mkd_status_view_custom_responder(rt);
		MV(rt, "removeFromSuperview");
		mkd_status_view_restore_responder(rt, nr);
	}
	if (btn) {
		MV1(rt, "setAppearance:", id, ap);
		mkd_assign((&d->bh),
		            MSG1(id, MID(rt, "heightAnchor"),
		                 "constraintEqualToConstant:", CGFloat,
		                 d->sfrm.size.height > 0 ?
		                         d->sfrm.size.height :
		                         22));
		MV1(d->bh, "setActive:", BOOL, YES);
		MV1(btn, "highlight:", BOOL, NO);
	} else if (!wind) {
		MV1(rt, "setTranslatesAutoresizingMaskIntoConstraints:", BOOL,
		    YES);
	}
	d->ret = mkd_status_lifecycle_retire_fallback(
		it, w, rt,
		(btn ? 0 : wind) || mkd_status_item_has_expanded(it), &d->id);
	if (!d->ret) {
		d->ret = mkd_status_registration_retire(it);
		if (!d->id && mkd_winnum(w) > 0)
			d->id = (uint64_t)mkd_winnum(w);
	}
	reg_ent(e, d->ret ? 0 : w);
	if (!d->ret)
		watch(e, NSWindowWillCloseNotification, w, ^{
		  mkd_status_registration_closed(w, eitem(e)), unhost(e, 0);
		  MV1(w, "orderOut:", id, 0);
		});
	CFRelease(rt);
}
static void
host_in(id w, id nat_items)
{
	id btn = 0, it, lg, ow, wr;
	Class px;
	int is_btn, i, clk, kvo, sv = 0, rt = 0;
	size_t k;
	if (!ML(w, "windowNumber") || mkd_status_model_context(w))
		return;
	it = mkd_obj_getter(w, "statusItem");
	if (!mkd_kind(it, SIT) || mkd_obj_getter(it, "_window") != w ||
	    !mkd_status_contract())
		return;
	if (!isrep(it) && (mkd_kind(it, SSI) || mkd_kind(it, LSI)) &&
	    !mkd_has(nat_items ? nat_items : mkd_status_native_items(), it))
		return;
	it = natitem(w, &btn, 1), kvo = is_kvo_class(btn),
	px = it ? mkproxy(object_getClass(btn), 0) : Nil;
	if (!it && mkd_st.hcust)
		it = custitem(w);
	if (!px && !kvo && (btn || !it))
		return;
	lg = logitem(it);
	clk = lg && mkd_eqs(MID(lg, "autosaveName"), "Clock");
	for (k = 0; lg && k < mkd_st.ninerts; k++) {
		sv |= mkd_st.inerts[k].win == w;
		rt |= mkd_st.inerts[k].item == lg;
		clk |= mkd_st.inerts[k].win &&
		       logitem(mkd_obj_getter(mkd_st.inerts[k].win, "statusItem")) ==
		               lg;
	}
	if (clk) {
		if (!sv) {
			struct irec *r = inert_push(1);
			if (r) {
				mkd_assign((&r->win), w);
				if (!rt && lg &&
				    (mkd_kind(lg, SSI) ||
				     mkd_status_registration_retire(lg)) &&
				    (mkd_status_lifecycle_inert(lg) ||
				     !mkd_kind(lg, SSI)))
					mkd_assign((&r->item), lg);
			}
		}
		return suspclk();
	}
	for (i = 0; i < VH_CNT; i++)
		if (!mkd_st.sths[i].method)
			return;
	if (isrep(it) ||
	    mkd_has(mkd_assoc(w, MKD_SEL("mkdMenubarStatusClosedItems")), it))
		return;
	ow = mkd_obj_getter(it, "view"), wr = btn ? MID(btn, "superview") : 0;
	is_btn = btn && (px || kvo) && !ow && wr && MID(wr, "superview") &&
	         mkd_count(MID(wr, "subviews")) == 1 &&
	         MID(MID(wr, "subviews"), "firstObject") == btn;
	if (!is_btn && !(ow && mkd_st.hcust && !btn))
		return;
	if ((!is_btn || mkd_st.hbtns) && !restr() && mkd_status_lifecycle_retire(it))
		return;
	if (MB(w, "isVisible") || MB(it, "isVisible"))
		hitem(w, it, is_btn ? wr : ow, is_btn ? btn : 0, px,
		      is_btn ? 0 : mkd_status_requires_window(ow));
}
static void
host(id w)
{
	host_in(w, 0);
}
static void
adopt(void)
{
	Class wc = (Class)CLS(SBW);
	id ws, w, nat, it;
	unsigned long i, n;
	if (!wc)
		return;
	mkd_st.sdirty = 1;
	MV(mkd_st.rej, "removeAllObjects");
	nat = mkd_status_native_items();
	for (i = 0, n = mkd_count(nat); i < n; i++)
		if (!isrep((it = mkd_at(nat, i))) &&
		    (w = mkd_obj_getter(it, "_window")) && !eby(EB_WN, w, 0))
			host_in(w, nat);
	ws = mkd_copy(MID(NSApp, "windows"));
	for (i = 0, n = mkd_count(ws); i < n; i++)
		if (IS((w = mkd_at(ws, i)), wc) && !eby(EB_WN, w, 0))
			host_in(w, nat);
	CFRelease(ws);
}
static void
unhost(id e, int rem)
{
	struct entry *d;
	id rt, btn, it, cell;
	int wk = 0, att;
	size_t k;
	if (!mkd_has(mkd_st.ents, e))
		return;
	CFRetain(e);
	d = DT(e);
	clear_pentry(e);
	if (mkd_st.st_pend_e == e) {
		mkd_popup_session_clear_pending(&mkd_st.st_sess);
		mkd_assign((&mkd_st.st_pend_e), 0);
		mkd_assign((&mkd_st.st_pend_m), 0);
	}
	if (mkd_st.st_replay.entry == e)
		clear_st_replay();
	if (mkd_popup_session_active(&mkd_st.st_sess) && mkd_st.st_cur_e == e)
		mkd_popup_session_cancel(&mkd_st.st_sess, 1);
	if (mkd_ar(objc_loadWeakRetained(&mkd_st.st_closed_e)) == e)
		objc_storeWeak(&mkd_st.st_closed_e, 0);
	if (mkd_ar(objc_loadWeakRetained(&mkd_st.st_replayed.entry)) == e)
		clear_st_replayed();
	if (mkd_ar(objc_loadWeakRetained(&mkd_st.st_in_e)) == e)
		objc_storeWeak(&mkd_st.st_in_e, 0);
	rmpairs(&d->obs);
	if (d->scene) {
		scwins(d->reps, 0);
		goto done;
	}
	rt = d->root;
	btn = d->btn;
	it = eitem(e);
	att = btn || (it && mkd_obj_getter(it, "view") == rt);
	if (d->ret && !d->lc) {
		wk = mkd_status_lifecycle_restore_fallback(it, d->orig, rem);
		if (!wk && !rem && it)
			mkd_status_registration_restore(it);
		d->ret = NO;
	}
	if (!rt)
		goto wake;
	setpdr(e, NO);
	MV1(rt, "setAppearance:", id, d->sap);
	mkd_setassoc(rt, MKD_SEL("mkdWindowlessTray"), 0);
	for (k = 0; k < mkd_st.nrt; k++)
		if (mkd_st.rts[k].v == rt) {
			mkd_st.rts[k] = mkd_st.rts[--mkd_st.nrt];
			break;
		}
	if (btn) {
		MV1(d->bh, "setActive:", BOOL, NO);
		mkd_assign((&d->bh), 0);
		d->hl = NO;
		d->pbtn = 0;
		if (d->px)
			object_getClass(btn) == d->px ?
				(void)object_setClass(btn, d->bcls) :
				(void)++mkd_st.kcls;
		if (d->cpx && (cell = MID(btn, "cell")) &&
		    object_getClass(cell) == d->cpx)
			object_setClass(cell, d->ccls);
	} else {
		MV1(rt, "setAutoresizingMask:", unsigned long, d->smsk);
	}
	if (!rem) {
		if (att && d->np && MID(rt, "superview") != d->np) {
			void *nr = mkd_status_view_custom_responder(rt);
			MV1(d->np, "addSubview:", id, rt);
			mkd_status_view_restore_responder(rt, nr);
		}
		if (!btn && d->sfrm.size.width >= 0)
			mkd_set_frame_if(rt, d->sfrm);
		MV1(rt, "setPostsFrameChangedNotifications:", BOOL, d->spost);
		MV1(rt, "setTranslatesAutoresizingMaskIntoConstraints:", BOOL,
		    d->str);
		if (att && d->ncs)
			MV1(CLS("NSLayoutConstraint"),
			    "activateConstraints:", id, d->ncs);
	}
wake:
	if (wk)
		mkd_status_lifecycle_wake_fallback(it);
done:
	MV1(mkd_st.ents, "removeObject:", id, e), CFRelease(e);
}
static void (*pub_sink_test)(const char *, const char *);
void
mkd_status_set_pub_sink_for_test(void (*fn)(const char *, const char *))
{
	pub_sink_test = fn;
}
int
mkd_status_pubmsg(const char *v, id msg)
{
	const char *utf8;

	if (!msg)
		return 0;
	utf8 = mkd_utf8(msg);
	if (mkd_st.pxtr)
		return mkd_status_owner_message(mkd_st.pxtr, v, utf8) ==
		       KERN_SUCCESS;
	if (pub_sink_test) {
		pub_sink_test(v, utf8);
		return 1;
	}
	return 0;
}
static const char *
ax_cstr(id obj)
{
	if (!obj)
		return NULL;
	if (mkd_kind(obj, "NSString"))
		return mkd_length(obj) ? mkd_utf8(obj) : NULL;
	if (mkd_kind(obj, "NSNumber")) {
		id s = MID(obj, "stringValue");
		return mkd_kind(s, "NSString") && mkd_length(s) ? mkd_utf8(s) :
		                                                  NULL;
	}
	return NULL;
}
static const char *
own_bundle_id(void)
{
	static char buf[128];
	static int loaded;

	if (!loaded) {
		id b = MC("NSBundle", "mainBundle");
		id bid = b ? MID(b, "bundleIdentifier") : nil;

		if (mkd_kind(bid, "NSString") && mkd_length(bid))
			strlcpy(buf, mkd_utf8(bid), sizeof(buf));
		loaded = 1;
	}
	return buf[0] ? buf : NULL;
}
static id
view_ax_value(id v)
{
	id val, subs;

	if (!v)
		return nil;
	val = mkd_obj_getter(v, "accessibilityValue");
	if (ax_cstr(val))
		return val;
	subs = mkd_responds(v, "subviews") ? MID(v, "subviews") : nil;
	if (mkd_count(subs) == 1) {
		val = mkd_obj_getter(mkd_at(subs, 0), "accessibilityValue");
		if (ax_cstr(val))
			return val;
	}
	return nil;
}
static const struct mkd_menubar_item *
classify_status_entry(id it, id v, id ax_dict)
{
	id lg = logitem(it), au = nil, ax_lb = nil;
	const char *bundle = own_bundle_id();
	const char *autosave = NULL, *title = NULL, *label = NULL;

	if (lg)
		au = MID(lg, "autosaveName");
	if (!mkd_kind(au, "NSString") || !mkd_length(au))
		au = it ? MID(it, "autosaveName") : nil;
	if (mkd_kind(au, "NSString") && mkd_length(au))
		autosave = mkd_utf8(au);
	if (v) {
		title = ax_cstr(mkd_obj_getter(v, "accessibilityTitle"));
		if (!title && mkd_kind(v, "NSButton"))
			title = ax_cstr(MID(v, "title"));
	}
	if (ax_dict)
		ax_lb = mkd_get(ax_dict, "axLabel");
	label = ax_cstr(ax_lb);
	if (!label && v)
		label = ax_cstr(mkd_obj_getter(v, "accessibilityLabel"));
	return mkd_menubar_item_from_status(bundle, autosave, title, label);
}
static const char *
timer_update_icon(struct entry *d, const char *lb_s, const char *val_s)
{
	int secs = mkd_menubar_timer_seconds(lb_s, val_s), paused;
	double now;

	if (secs <= 0) {
		if (d) {
			d->timer_secs = 0;
			d->timer_run = 0;
			d->timer_chg_at = 0.0;
		}
		return "chronometer";
	}
	paused = (lb_s && strcasestr(lb_s, "paused")) ||
	         (val_s && strcasestr(val_s, "paused"));
	if (!d)
		return mkd_menubar_timer_icon(secs, !paused);
	now = mkd_uptime();
	if (paused) {
		d->timer_run = 0;
		d->timer_secs = secs;
		d->timer_chg_at = now;
	} else if (d->timer_secs <= 0) {
		d->timer_secs = secs;
		d->timer_run = 1;
		d->timer_chg_at = now;
	} else if (secs != d->timer_secs) {
		if (secs < d->timer_secs)
			d->timer_run = 1;
		d->timer_secs = secs;
		d->timer_chg_at = now;
	} else if (d->timer_run && now - d->timer_chg_at >= 2.2) {
		d->timer_run = 0;
	}
	return mkd_menubar_timer_icon(secs, d->timer_run);
}
static const char *
classify_applet_meta(struct entry *d, const char *ap, id btn,
                     const char *lb_s, const char *val_s, char *ibuf,
                     size_t isz, char *lbuf, size_t lsz)
{
	ibuf[0] = '\0';
	lbuf[0] = '\0';
	if (!ap)
		return NULL;
	if (EQ(ap, "focus"))
		return mkd_menubar_focus_icon(lb_s, val_s);
	if (EQ(ap, "voicecontrol"))
		return mkd_menubar_voice_icon(lb_s, val_s);
	if (EQ(ap, "audiovideo"))
		return mkd_menubar_audiovideo_icon(lb_s, val_s);
	if (EQ(ap, "nightshift"))
		return mkd_menubar_nightshift_icon(lb_s, val_s);
	if (EQ(ap, "timer")) {
		mkd_menubar_timer_label(lb_s, val_s, lbuf, lsz);
		return timer_update_icon(d, lb_s, val_s);
	}
	if (EQ(ap, "weather")) {
		const char *sym = NULL, *bt = NULL;
		id img = btn && mkd_responds(btn, "image") ?
		                 MID(btn, "image") :
		                 nil;
		if (img) {
			sym = ax_cstr(mkd_obj_getter(img, "name"));
			if (!sym)
				sym = ax_cstr(mkd_obj_getter(
					img, "accessibilityDescription"));
		}
		if (btn && mkd_responds(btn, "title"))
			bt = ax_cstr(MID(btn, "title"));
		mkd_menubar_weather_parse(sym, lb_s, val_s ? val_s : bt, ibuf,
		                          isz, lbuf, lsz);
		return ibuf[0] ? ibuf : NULL;
	}
	return NULL;
}
static void
apply_item_meta(id s, struct entry *d, const char *ap, id btn,
                const char *lb_s, const char *val_s)
{
	char ibuf[48], lbuf[32];
	const char *ic = classify_applet_meta(d, ap, btn, lb_s, val_s, ibuf,
	                                      sizeof(ibuf), lbuf,
	                                      sizeof(lbuf));

	if (lbuf[0])
		mkd_put(s, "label", STR(lbuf));
	if (ic)
		mkd_put(s, "icon", STR(ic));
}
static id
pubframe(const struct MkdStatusOrder *slot, CGFloat x, CGFloat y, CGSize sz,
         CGFloat ch, CGFloat sc, int is_own)
{
	id e = slot->value;
	static const char *const ak[3] = { "applet", "icon", "label" };
	SEL as[3];
	struct entry *d = DT(e);
	id it = eitem(e), s = mkd_dict(), v, av, lb, val;
	double pos = slot->position;
	int k;
	mkd_put(s, "window", mkd_u64(IDV(e)));
	mkd_put(s, "port", mkd_remote_own_port());
	mkd_put(s, "x", mkd_number(x - mkd_st.pright));
	mkd_put(s, "y", mkd_number(y - mkd_st.py_));
	mkd_put(s, "width", mkd_number(sz.width));
	mkd_put(s, "height", mkd_number(ch));
	mkd_put(s, "length", mkd_number(is_own ? 22 : sz.width));
	mkd_put(s, "sequence", mkd_u64(slot->sequence));
	mkd_put(s, "raster", mkd_boolean(d->rast));
	mkd_put(s, "scale", mkd_number(sc));
	if (isfinite(pos))
		mkd_put(s, "position", mkd_number(pos));
	if (d->scene) {
		v = mkd_status_scene_item(d->root);
		lb = mkd_obj_getter(v, "accessibilityLabel");
		val = mkd_obj_getter(v, "accessibilityValue");
		if (d->ap) {
			mkd_put(s, "applet", STR(d->ap));
			mkd_put(s, "interactive", mkd_boolean(1));
			if (EQ(d->ap, "controlcenter"))
				mkd_put(s, "icon",
				        STR((mkd_st.ploc ==
				             MKD_PANEL_LOCATION_BOTTOM) !=
				                            d->open ?
				                    "arrow-up" :
				                    "arrow-down"));
			else
				apply_item_meta(s, d, d->ap, nil, ax_cstr(lb),
				                ax_cstr(val));
		}
		mkd_put(s, "axLabel",
		        (mkd_kind(lb, "NSString") ? lb : d->scene));
		mkd_put(s, "axEnabled", mkd_boolean(v != nil));
		mkd_put(s, "position",
		        mkd_number(-CGRectGetMaxX(mkd_frame(d->orig))));
		return s;
	}
	v = CTRL(d);
	{
		int has_menu = it && (MID(it, "menu") != 0 ||
		                      mkd_status_item_has_expanded(it));
		if (d->dirty || !d->ax_dict || d->ax_view != v ||
		    d->ax_menu != has_menu) {
			mkd_assign(&d->ax_dict,
			           mkd_status_accessibility(v, has_menu));
			d->ax_view = v;
			d->ax_menu = has_menu;
		}
		if (d->ax_dict)
			MV1(s, "addEntriesFromDictionary:", id, d->ax_dict);
	}
	{
		const struct mkd_menubar_item *mit =
			classify_status_entry(it, v, d->ax_dict);
		if (mit && mit->placement != MKD_ITEM_CLOCK) {
			d->ap = mit->id;
			d->dyn = (mit->flags & MKD_ITEM_OWNER_DYNAMIC) != 0;
			mkd_put(s, "applet", STR(mit->id));
			mkd_put(s, "length", mkd_number(22));
			apply_item_meta(s, d, mit->id, d->btn,
			                ax_cstr(d->ax_dict ?
			                                mkd_get(d->ax_dict,
			                                        "axLabel") :
			                                nil),
			                ax_cstr(view_ax_value(v)));
		} else {
			d->ap = NULL;
			d->dyn = NO;
		}
	}
	as[0] = MKD_SEL("mkdTrayApplet");
	as[1] = MKD_SEL("mkdTrayAppletIcon");
	as[2] = MKD_SEL("mkdTrayAppletLabel");
	for (k = 0; k < 3; k++)
		if ((av = vstr(v, as[k])))
			mkd_set(s, STR(ak[k]), av);
	return s;
}
static void
rframe(id e, CGRect f, CGFloat sc)
{
	struct entry *d = DT(e);
	IOSurfaceRef sf, pv;
	int pub = 0;
	const double *fg = mkd_st.text_color;

	if (mkd_st.has_text_color)
		mkd_status_render_appearance(d->root, fg[0], fg[1], fg[2]);
	mkd_st.rndr = 1;
	sf = mkd_status_render_cached(&d->cvs, d->scene ? nil : d->root,
	                               CTRL(d), f.size.width, f.size.height,
	                               sc, d->hl, d->px_s);
	mkd_st.rndr = 0;
	++mkd_st.pxr;
	++d->rnd;
	if (!sf) {
		d->dirty = NO;
		++mkd_st.pxf;
		return;
	}
	pv = d->px_s ? (IOSurfaceRef)CFRetain(d->px_s) : NULL;
	mkd_st.pxlast = mkd_st.pxtr ? mkd_status_owner_publish(mkd_st.pxtr, IDV(e), sf, &d->px_s,
	                                          &pub) :
	                mkd_status_publish_pixels(
				mkd_utf8(mkd_remote_channel(
					"org.makde.panel.status-pixels")),
				&mkd_st.pxhost, IDV(e), sf, &d->px_s, &pub);
	if (!mkd_st.pxlast) {
		d->dirty = NO;
		if (pub && (++mkd_st.pxp, ++d->pub, pv && pv != d->px_s)) {
			DS(&d->rel_s);
			d->rel_s = pv;
			pv = NULL;
		}
	} else if (++mkd_st.pxf, mkd_st.pxlast == MACH_SEND_TIMED_OUT) {
		mkd_status_retry_schedule(&mkd_st.pxret, schedlay);
	}
	CFRelease(sf);
	DS(&pv);
}
static id
rsurf(const struct MkdStatusOrder *slot, CGFloat x, CGFloat y, CGSize sz,
      CGFloat ch, int is_own, CGRect *rf, CGFloat *rsc)
{
	id e = slot->value;
	struct entry *d = DT(e);
	CGSize cell = d->cell.width > 0 ? d->cell : CGSizeMake(sz.width, ch);
	CGRect f = { CGPointZero, cell };
	id sc_src = d->orig ? d->orig : sscr(e);
	CGFloat sc =
		d->ssc > 0 ?
			d->ssc :
			(sc_src ? MSG(CGFloat, sc_src, "backingScaleFactor") :
			          0);
	CGPoint org;
	sc = sc > 0 ? sc : 1;
	if (rsc)
		*rsc = 0;
	if (!d->scene && !d->pdr) {
		if (d->btn) {
			if (!CGSizeEqualToSize(d->rsz, f.size)) {
				d->rsz = f.size;
				d->dirty = YES;
			}
		} else {
			CGSize target = is_own ? cell : sz;
			mkd_status_model_resize(d->root, target.width,
			                        target.height);
			if (mkd_status_content_place(d->root, sz, cell,
			                             is_own))
				d->dirty = YES;
		}
		org = mkd_status_content_origin(d->root, CTRL(d), cell, sc);
		mkd_status_model_align(d->root, org.x, org.y);
		if (!CGPointEqualToPoint(org, d->dorg)) {
			d->dorg = org;
			vslot(d->root, dslot(e), NULL);
		}
		if (d->psc != sc) {
			d->psc = sc;
			d->dirty = YES;
		}
	}
	if (d->pbd && !d->pdr && !d->scene) {
		d->last_rf = f;
		d->last_rsc = sc;
		d->last_rsz = sz;
	} else {
		d->last_rf = CGRectZero;
		d->last_rsc = 0;
	}
	if (d->dirty && d->pbd && !d->pdr && rf && rsc) {
		*rf = f;
		*rsc = sc;
	}
	{
		id res = pubframe(slot, x, y, sz, ch, sc, is_own);
		if (d->pdr)
			d->dirty = NO;
		return res;
	}
}
static void
sync_lc(void)
{
	id sn = mkd_status_lifecycle_items(), cp = mkd_copy(mkd_st.ents), cd, e, ow,
	   it, rt, vw;
	uint64_t idv, sq;
	struct entry *d;
	unsigned long i, nc = mkd_count(cp), ns = mkd_count(sn);
	CFMutableSetRef sn_set = CFSetCreateMutable(NULL, (CFIndex)ns, NULL);
	CFMutableSetRef live_items =
		CFSetCreateMutable(NULL, (CFIndex)nc, NULL);

	if (sn_set)
		for (i = 0; i < ns; i++)
			CFSetAddValue(sn_set, mkd_at(sn, i));
	for (i = 0; i < nc; i++) {
		cd = mkd_at(cp, i);
		d = DT(cd);
		ow = objc_loadWeakRetained((id *)&d->item);
		if (d->lc) {
			int keep = ow &&
			           (sn_set ? CFSetContainsValue(sn_set, ow) :
			                     mkd_has(sn, ow)) &&
			           mkd_status_lifecycle_info(ow, &rt, NULL,
			                                     NULL, NULL) &&
			           rt == d->root;
			if (!keep) {
				unhost(cd, 0);
				mkd_rel(ow);
				continue;
			}
		}
		if (ow && live_items)
			CFSetAddValue(live_items, ow);
		mkd_rel(ow);
	}
	CFRelease(cp);
	if (sn_set)
		CFRelease(sn_set);
	for (i = 0; i < ns; i++) {
		it = mkd_at(sn, i);
		if (!mkd_status_lifecycle_info(it, &rt, &vw, &idv, &sq))
			continue;
		if (live_items ? CFSetContainsValue(live_items, it) :
		                 eby(EB_IT, it, 0) != nil)
			continue;
		e = init_ent(it, rt, mkd_kind(vw, "NSButton") ? vw : 0, Nil);
		d = DT(e);
		d->lc = YES;
		d->id = idv;
		d->seq = sq;
		reg_ent(e, 0);
		if (live_items)
			CFSetAddValue(live_items, it);
	}
	if (live_items)
		CFRelease(live_items);
}
static void
stop_sc_tmr(void)
{
	dispatch_source_t t = mkd_st.sc_tmr;

	mkd_st.sc_tmr = NULL;
	mkd_st.sc_polls = 0;
	if (t) {
		dispatch_source_cancel(t);
		dispatch_release(t);
	}
}
static void
stopsw(void)
{
	rmpairs(&mkd_st.sobs);
	stop_sc_tmr();
}
static uint64_t
scene_id(const char *s)
{
	uint64_t h = UINT64_C(14695981039346656037);
	for (; s && *s; s++)
		h = (h ^ (unsigned char)*s) * UINT64_C(1099511628211);
	return UINT64_C(0x0010000000000000) |
	       ((h ^ (h >> 52)) & UINT64_C(0x000fffffffffffff));
}
static void
sc_poll_tick(void)
{
	id ws, w, v, k;
	unsigned long i, n;
	if (!mkd_st.inst || mkd_st.lpend || st_sleeping())
		return;
	ws = MID(NSApp, "windows");
	for (i = 0, n = mkd_count(ws); i < n; i++) {
		if (!SCU((w = mkd_at(ws, i))))
			continue;
		v = MID(w, "contentView");
		k = mkd_obj_getter(mkd_status_scene_item(v),
		                   "accessibilityIdentifier");
		if (mkd_kind(k, "NSString") && mkd_length(k) &&
		    (mkd_status_scene_builtin(mkd_utf8(k)) ||
		     (v && MID(v, "layer") && !MB(v, "isHidden") &&
		      !mkd_empty_rect(mkd_bounds(v)))))
			return sdirty_cb();
	}
	if (++mkd_st.sc_polls >= ST_SC_MAX_POLLS)
		stop_sc_tmr();
}
static void
fnv_str(uint64_t *h, const char *s)
{
	const unsigned char *p = (const unsigned char *)s;

	if (p)
		for (; *p; p++)
			*h = (*h ^ *p) * UINT64_C(1099511628211);
	*h = (*h ^ 0xffU) * UINT64_C(1099511628211);
}
static uint64_t
dyn_state_sig(void)
{
	uint64_t h = UINT64_C(14695981039346656037);
	unsigned long i, n = mkd_count(mkd_st.ents);

	for (i = 0; i < n; i++) {
		struct entry *d = DT(mkd_at(mkd_st.ents, i));
		const struct mkd_menubar_item *it;
		const char *lb_s, *val_s, *ic;
		char ibuf[48], lbuf[32];
		id v;

		if (!d->scene || !d->ap)
			continue;
		it = mkd_menubar_item_find(d->ap);
		if (!it || !(it->flags & MKD_ITEM_OWNER_DYNAMIC))
			continue;
		v = mkd_status_scene_item(d->root);
		lb_s = ax_cstr(mkd_obj_getter(v, "accessibilityLabel"));
		val_s = ax_cstr(mkd_obj_getter(v, "accessibilityValue"));
		ic = classify_applet_meta(d, d->ap, nil, lb_s, val_s, ibuf,
		                          sizeof(ibuf), lbuf, sizeof(lbuf));
		fnv_str(&h, d->ap);
		fnv_str(&h, ic);
		fnv_str(&h, lbuf);
	}
	return h;
}
static void
stop_dyn_tmr(void)
{
	dispatch_source_t t = mkd_st.dyn_tmr;

	mkd_st.dyn_tmr = NULL;
	mkd_st.dyn_iv_ms = 0;
	mkd_st.dyn_sig = 0;
	mkd_st.dyn_sig_valid = 0;
	if (t) {
		dispatch_source_cancel(t);
		dispatch_release(t);
	}
}
dispatch_source_t
mkd_status_arm_timer(uint64_t delay_ms, uint64_t interval_ms,
                     uint64_t leeway_ms, dispatch_block_t on_fire,
                     dispatch_block_t on_cancel)
{
	dispatch_source_t t = dispatch_source_create(
		DISPATCH_SOURCE_TYPE_TIMER, 0, 0, dispatch_get_main_queue());
	if (!t)
		return NULL;
	dispatch_group_enter(mkd_calls());
	dispatch_source_set_cancel_handler(t, ^{
	  if (on_cancel)
		  on_cancel();
	  dispatch_group_leave(mkd_calls());
	});
	dispatch_source_set_event_handler(t, on_fire);
	dispatch_source_set_timer(
		t,
		dispatch_time(DISPATCH_TIME_NOW,
		              (int64_t)(delay_ms * NSEC_PER_MSEC)),
		interval_ms ? interval_ms * NSEC_PER_MSEC :
			      DISPATCH_TIME_FOREVER,
		leeway_ms * NSEC_PER_MSEC);
	dispatch_resume(t);
	return t;
}
static uint64_t
dyn_item_interval_ms(const struct entry *d)
{
	if (!d || !d->scene || !d->ap)
		return 0;
	if (EQ(d->ap, "timer"))
		return d->timer_secs > 0 && d->timer_run ? 1000 : 5000;
	if (EQ(d->ap, "weather"))
		return 30000;
	if (EQ(d->ap, "focus") || EQ(d->ap, "nightshift"))
		return 5000;
	return 2000;
}
static void
sync_dyn_tmr(void)
{
	uint64_t want = 0;
	unsigned long i, n = mkd_count(mkd_st.ents);
	dispatch_source_t t;

	for (i = 0; i < n; i++) {
		struct entry *d = DT(mkd_at(mkd_st.ents, i));
		const struct mkd_menubar_item *it;
		uint64_t iv;

		if (!d->scene || !d->ap)
			continue;
		it = mkd_menubar_item_find(d->ap);
		if (!it || !(it->flags & MKD_ITEM_OWNER_DYNAMIC))
			continue;
		iv = dyn_item_interval_ms(d);
		if (iv && (!want || iv < want))
			want = iv;
	}
	if (want == mkd_st.dyn_iv_ms && !st_sleeping())
		return;
	stop_dyn_tmr();
	if (!want || !mkd_st.inst || st_sleeping())
		return;
	mkd_st.dyn_iv_ms = want;
	mkd_st.dyn_sig = dyn_state_sig();
	mkd_st.dyn_sig_valid = 1;
	t = mkd_status_arm_timer(
		want, want, want / 4,
		^{
		  uint64_t sig;

		  if (!mkd_st.dyn_tmr || !mkd_st.inst)
			  return;
		  sig = dyn_state_sig();
		  if (!mkd_st.dyn_sig_valid || sig != mkd_st.dyn_sig) {
			  mkd_st.dyn_sig = sig;
			  mkd_st.dyn_sig_valid = 1;
			  schedlay();
		  }
		},
		NULL);
	if (!t) {
		mkd_st.dyn_iv_ms = 0;
		mkd_st.dyn_sig_valid = 0;
		return;
	}
	mkd_st.dyn_tmr = t;
}
static void
syncsc(void)
{
	id ws, nms, nm, cp, e, w, rs, nc;
	const char *idv, *ap;
	struct entry *d;
	unsigned long i, n;
	size_t k;
	int un = 0, isclk;
	ws = mkd_status_scene_windows(&un);
	mkd_st.sdirty = 0;
	for (k = mkd_st.ninerts; k > 0; k--) {
		struct irec *r = &mkd_st.inerts[k - 1];
		if (!(nm = r->scene))
			continue;
		if ((rs = MSG1(id, ws, "objectForKey:", id, nm))) {
			iscene(nm, rs, r->clk);
			mkd_del(ws, nm);
		} else {
			scwins(r->wins, 0);
			mkd_rel(r->scene);
			mkd_rel(r->wins);
			*r = mkd_st.inerts[--mkd_st.ninerts];
		}
	}
	for (cp = mkd_copy(mkd_st.ents), i = 0, n = mkd_count(cp); i < n;
	     i++) {
		e = mkd_at(cp, i);
		d = DT(e);
		if (!d->scene)
			continue;
		if (!(rs = MSG1(id, ws, "objectForKey:", id, d->scene))) {
			unhost(e, 0);
			continue;
		}
		sc_swap(&d->reps, rs);
		w = mkd_status_scene_representative(rs);
		mkd_assign((&d->orig), w);
		mkd_assign((&d->root), MID(w, "contentView"));
		if (!d->ap) {
			const char *lb = ax_cstr(
				mkd_obj_getter(mkd_status_scene_item(d->root),
				               "accessibilityLabel"));
			const char *ap2 = mkd_status_scene_applet_labeled(
				mkd_utf8(d->scene), lb);
			if (ap2) {
				d->ap = ap2;
				d->rast = NO;
				d->dirty = NO;
			}
		}
		if (d->rast)
			d->dirty = YES;
		mkd_del(ws, d->scene);
	}
	CFRelease(cp);
	nms = MID(ws, "allKeys");
	for (i = 0, n = mkd_count(nms); i < n; i++) {
		long wn;
		const char *lb;
		nm = mkd_at(nms, i);
		idv = mkd_utf8(nm);
		rs = MSG1(id, ws, "objectForKey:", id, nm);
		if (!(w = mkd_status_scene_representative(rs))) {
			un = 1;
			continue;
		}
		isclk = EQ(idv, "com.apple.menuextra.clock");
		if (isclk) {
			iscene(nm, rs, 1);
			continue;
		}
		lb = ax_cstr(mkd_obj_getter(
			mkd_status_scene_item(MID(w, "contentView")),
			"accessibilityLabel"));
		ap = mkd_status_scene_applet_labeled(idv, lb);
		if (!(e = e_new()))
			continue;
		wn = mkd_winnum(w);
		d = DT(e);
		mkd_assign((&d->scene), nm);
		sc_swap(&d->reps, rs);
		mkd_assign((&d->orig), w);
		mkd_assign((&d->root), MID(w, "contentView"));
		d->id = wn > 0 ? (uint64_t)wn : scene_id(idv), d->ap = ap;
		if (!ap)
			d->rast = d->dirty = YES;
		mkd_add(mkd_st.ents, e);
	}
	sync_dyn_tmr();
	stopsw();
	if (!un)
		return;
	nc = mkd_nc();
	addobs(&mkd_st.sobs, nc, NSWindowDidExposeNotification, 0, 0,
	       ^(id note) {
		 if (mkd_st.inst && SCU(MID(note, "object")))
			 sdirty_cb();
	       });
	if (!st_sleeping()) {
		mkd_st.sc_polls = 0;
		mkd_st.sc_tmr = mkd_status_arm_timer(
			250, 250, 50,
			^{
			  if (mkd_st.sc_tmr)
				  sc_poll_tick();
			},
			NULL);
	}
}
static int
layout_visible(id e, id native)
{
	struct entry *d = DT(e);
	id item, window;

	if (d->scene)
		return 1;
	item = eitem(e);
	if (!item ||
	    (!d->lc &&
	     (mkd_status_lifecycle_fallback_removed(item) ||
	      (d->ret && (mkd_kind(item, SSI) || mkd_kind(item, LSI)) &&
	       native && !mkd_has(native, item))))) {
		unhost(e, 1);
		return 0;
	}
	mkd_status_model_show(d->root, d->svis);
	if (!d->rast || d->btn || mkd_obj_getter(item, "view") == d->root)
		return MB(item, "isVisible");

	/* The owner replaced its custom view. Rebuild on the next pass. */
	window = d->orig ? (id)CFRetain(d->orig) : nil;
	unhost(e, 0);
	if (window) {
		host(window);
		CFRelease(window);
	}
	schedlay();
	return 0;
}

static size_t
layout_order(id snapshot, size_t count, struct MkdStatusOrder *order)
{
	id native = mkd_status_native_items();
	size_t i, n = 0;

	for (i = 0; i < count; i++) {
		id e = mkd_at(snapshot, i);

		if (layout_visible(e, native))
			order[n++].value = e;
	}
	for (i = 0; i < n; i++) {
		id e = order[i].value;
		struct entry *d = DT(e);

		if (d->rast && d->btn && !d->pdr)
			MV(d->root, "layoutSubtreeIfNeeded");
		order[i].position = mkd_status_preferred_position(eitem(e));
		order[i].sequence = eseq(e);
		order[i].index = i;
	}
	mkd_status_order(order, n);
	return n;
}

static void
publish_layout(struct MkdStatusOrder *order, size_t count)
{
	struct TrayGridMetrics grid =
		tray_grid_metrics((int)lround(mkd_st.pht), count);
	struct render_slot {
		CGRect frame;
		CGFloat scale;
		uint8_t own;
	} *slots;
	size_t i;
	int uniform = count > 0;
	CGFloat total = 0, x, height;
	id surfaces, message;

	slots = count ? calloc(count, sizeof(*slots)) : NULL;
	for (i = 0; i < count; i++) {
		id e = order[i].value;
		struct entry *d = DT(e);
		int is_own = d->ap ||
		             flag_or(mkd_obj_getter(eitem(e), "view"),
		                     MKD_SEL("mkdOwnTrayView"), 0);
		if (slots)
			slots[i].own = (uint8_t)is_own;
		if (is_own) {
			total += grid.cellWidth;
		} else {
			uniform = 0;
			total += mkd_frame(d->root).size.width;
		}
	}
	if (uniform)
		total = grid.columns * grid.cellWidth;
	flush_popup_state(0);
	if (total != mkd_st.awid &&
	    mkd_status_pubmsg("status",
	                      fmt("%d %.2f", (int)getpid(), (double)total)))
		mkd_st.awid = total;
	if (mkd_st.pright < 0) {
		free(slots);
		return;
	}

	surfaces = mkd_arr();
	height = uniform ? grid.cellHeight : mkd_st.pht;
	x = mkd_st.pright;
	for (i = 0; i < count; i++) {
		id e = order[i].value, surface;
		struct entry *d = DT(e);
		CGSize size = mkd_frame(d->root).size;
		CGFloat y = mkd_st.py_;

		int is_own = slots ? slots[i].own : (d->ap != NULL);
		if (is_own)
			size.width = grid.cellWidth;
		if (uniform) {
			x = mkd_st.pright - (i / grid.rows + 1) * grid.cellWidth;
			y = mkd_st.py_ + mkd_st.pht - (i % grid.rows + 1) * height;
		} else {
			x -= size.width;
		}
		if (d->scene && d->ap) {
			d->dirty = NO;
			surface =
				pubframe(&order[i], x, y, size, height, 1, 1);
		} else {
			surface = rsurf(&order[i], x, y, size, height, is_own,
			                slots ? &slots[i].frame : NULL,
			                slots ? &slots[i].scale : NULL);
		}
		if (surface)
			mkd_add(surfaces, surface);
	}
	/* Owners must announce the surface identities before sending pixels.
	 */
	message = tray_msg(surfaces);
	if ((!mkd_st.psurfs || !mkd_eq(mkd_st.psurfs, message)) &&
	    mkd_status_pubmsg("tray", message))
		mkd_assign((&mkd_st.psurfs), message);
	if (mkd_st.dyn_tmr) {
		sync_dyn_tmr();
		if (mkd_st.dyn_tmr) {
			mkd_st.dyn_sig = dyn_state_sig();
			mkd_st.dyn_sig_valid = 1;
		}
	}
	for (i = 0; slots && i < count; i++)
		if (slots[i].scale > 0)
			rframe(order[i].value, slots[i].frame, slots[i].scale);
	free(slots);
}

static void
layout(void)
{
	struct MkdStatusOrder *order;
	id snapshot;
	size_t count;
	void *pool;

	mkd_st.lpend = 0;
	mkd_st.px_pend = 0;
	if (!mkd_st.inst)
		return;
	pool = objc_autoreleasePoolPush();
	sync_lc();
	++mkd_st.nlay;
	mkd_st.laying = 1;
	if (mkd_st.sdirty)
		syncsc();
	snapshot = mkd_copy(mkd_st.ents);
	count = mkd_count(snapshot);
	order = count ? calloc(count, sizeof(*order)) : NULL;
	if (count && !order) {
		CFRelease(snapshot);
		mkd_st.laying = 0;
		objc_autoreleasePoolPop(pool);
		return;
	}
	count = layout_order(snapshot, count, order);
	publish_layout(order, count);
	free(order);
	CFRelease(snapshot);
	mkd_st.laying = 0;
	objc_autoreleasePoolPop(pool);
}
static void
px_flush(void)
{
	id snapshot;
	unsigned long i, n;
	void *pool;
	int fallback = 0;

	mkd_st.px_pend = 0;
	if (!mkd_st.inst || mkd_st.lpend)
		return;
	if (st_sleeping()) {
		mkd_st.sleep_dirty = 1;
		return;
	}
	if (mkd_st.pright < 0 || !mkd_st.psurfs || mkd_st.sdirty) {
		layout();
		return;
	}
	pool = objc_autoreleasePoolPush();
	snapshot = mkd_copy(mkd_st.ents);
	n = mkd_count(snapshot);
	for (i = 0; i < n; i++) {
		id e = mkd_at(snapshot, i), it, sc_src;
		struct entry *d = DT(e);
		CGFloat sc;
		CGSize sz;

		if (!d->dirty)
			continue;
		if (d->scene || !d->rast || !d->pbd || d->pdr || d->btn ||
		    d->dyn || d->last_rsc <= 0 ||
		    mkd_empty_rect(d->last_rf)) {
			fallback = 1;
			break;
		}
		it = eitem(e);
		if (!it || mkd_obj_getter(it, "view") != d->root) {
			fallback = 1;
			break;
		}
		if (!MB(it, "isVisible"))
			continue;
		sc_src = d->orig ? d->orig : sscr(e);
		sc = d->ssc > 0 ?
		             d->ssc :
		             (sc_src ? MSG(CGFloat, sc_src,
		                           "backingScaleFactor") :
		                       0);
		sc = sc > 0 ? sc : 1;
		sz = mkd_frame(d->root).size;
		if (sc != d->last_rsc || !CGSizeEqualToSize(sz, d->last_rsz)) {
			fallback = 1;
			break;
		}
		rframe(e, d->last_rf, d->last_rsc);
	}
	CFRelease(snapshot);
	objc_autoreleasePoolPop(pool);
	if (fallback)
		layout();
}
static void
schedpx(void)
{
	unsigned long sc;
	if (!mkd_mainthread()) {
		dispatch_group_enter(mkd_calls()),
			dispatch_async(dispatch_get_main_queue(), ^{
			  schedpx(), dispatch_group_leave(mkd_calls());
			});
		return;
	}
	if (mkd_st.lpend || mkd_st.px_pend)
		return;
	if (st_sleeping()) {
		mkd_st.sleep_dirty = 1;
		return;
	}
	mkd_st.px_pend = 1;
	sc = mkd_st.gen;
	rl_run(^{
	  if (sc == mkd_st.gen)
		  px_flush();
	});
}
void
schedlay(void)
{
	unsigned long sc;
	if (!mkd_mainthread()) {
		dispatch_group_enter(mkd_calls()),
			dispatch_async(dispatch_get_main_queue(), ^{
			  schedlay(), dispatch_group_leave(mkd_calls());
			});
		return;
	}
	if (mkd_st.lpend)
		return;
	if (st_sleeping()) {
		mkd_st.sleep_dirty = 1;
		return;
	}
	mkd_st.lpend = 1;
	sc = mkd_st.gen;
	rl_run(^{
	  if (sc == mkd_st.gen) {
		  if (st_sleeping()) {
			  mkd_st.lpend = 0;
			  mkd_st.sleep_dirty = 1;
		  } else {
			  layout();
		  }
	  }
	});
}
int
addhooks_op(struct mkd_addhook *hk, Class cls, const struct addhook_desc *d,
            size_t n, int fin)
{
	size_t i;
	if (!cls) {
		while (n--)
			mkd_addhook_rm(&hk[n], d[n].sel, d[n].imp, fin);
		return 1;
	}
	if (!mkd_addhook_set(&hk[0], cls, d[0].sel, d[0].enc, d[0].imp))
		return 0;
	for (i = 1; i < n; i++)
		mkd_addhook_set(&hk[i], cls, d[i].sel, d[i].enc, d[i].imp);
	return 1;
}
static void
unhookall(int fin)
{
	id ks;
	unsigned long j, n;
	clear_st_replay();
	clear_st_replayed();
	objc_storeWeak(&mkd_st.st_in_e, 0);
	mkd_st.st_in_btn = 0;
	mkd_st.st_in_ts = mkd_st.st_in_at = 0.0;
	tray_switch_finish(nil);
	mkd_popup_session_teardown(&mkd_st.st_sess);
	if (!mkd_popup_session_active(&mkd_st.st_sess)) {
		mkd_assign((&mkd_st.st_cur_e), 0);
		mkd_assign((&mkd_st.st_cur_m), 0);
		mkd_assign((&mkd_st.st_pend_e), 0);
		mkd_assign((&mkd_st.st_pend_m), 0);
		objc_storeWeak(&mkd_st.st_closed_e, 0);
	}
	mod_unhook_all(fin);
	gmon_uninstall();
	exp_unhook_all(fin);
	mkd_status_banner_uninstall(fin);
	mkd_hook_remove(&mkd_st.agent_monitor);
	mkd_hook_remove(&mkd_st.timrh);
	mkd_hook_remove(&mkd_st.timmh);
	mkd_st.tim_dirty = mkd_st.tim_open = 0;
	for (ks = mkd_map_keys(mkd_st.pops), j = 0, n = mkd_count(ks); j < n; j++)
		pop_detach(mkd_at(ks, j));
	mkd_assign((&mkd_st.pops), 0);
	mkd_hook_table_remove(mkd_st.sths, SH_CNT);
	if (mkd_st.ancs)
		MV(mkd_st.ancs, "removeAllObjects");
	if (fin) {
		mkd_status_menus_stop();
		mkd_work_area_notifications_restore();
	}
	mkd_status_registration_unhook();
	mkd_status_model_unhook();
	mkd_st_obs_drain();
	mkd_st.mst = "off";
}
static int
restore(int kc)
{
	id cp, ks, e;
	unsigned long i, n;
	int ok = 1;
	if (!mkd_status_lifecycle_unhook())
		return 0;
	mkd_work_area_notifications_restore();
	++mkd_st.gen;
	mkd_st.pflt = 1;
	mkd_st.ploc = MKD_PANEL_LOCATION_TOP;
	mkd_st.inst = mkd_st.lpend = mkd_st.px_pend = mkd_st.sdirty = 0;
	mkd_st.sleep_mask = 0;
	mkd_st.sleep_dirty = 0;
	mkd_st.sc_polls = 0;
	stopsw();
	stop_dyn_tmr();
	rmpairs(&mkd_st.obs);
	mod_unhook_all(0);
	exp_unhook_all(0);
	for (ks = mkd_map_keys(mkd_st.pops), i = 0, n = mkd_count(ks); i < n;
	     i++)
		pop_detach(mkd_at(ks, i));
	mkd_assign((&mkd_st.pops), 0);
	mkd_status_scene_set_retire(0, NULL);
	for (cp = mkd_st.ents ? mkd_copy(mkd_st.ents) : 0, i = 0,
	    n = mkd_count(cp);
	     i < n; i++) {
		e = mkd_at(cp, i);
		if (mkd_try_block(
			    ^{
			      unhost(e, 0);
			    },
			    NULL)) {
			fprintf(stderr, "Status restoration failed\n");
			MV1(mkd_st.ents, "removeObject:", id, e);
			ok = 0;
		}
	}
	mkd_rel(cp);
	DP(&mkd_st.pxhost);
	mkd_status_retry_cancel(&mkd_st.pxret);
	irestore();
	mkd_status_banner_clear_slots();
	mkd_status_menus_stop();
	mkd_st.role = 0;
	mkd_status_agent_restore();
	if (mkd_st.awid >= 0)
		mkd_status_pubmsg("status", fmt("%d -1", (int)getpid()));
	if (mkd_st.cfg)
		mkd_status_pubmsg("tray", tray_msg(MC("NSArray", "array")));
	mkd_assign((&mkd_st.psurfs), 0);
	mkd_st.awid = mkd_st.pright = -1;
	unhookall(0);
	flush_popup_state(1);
	mkd_assign((&mkd_st.ppop_msg), 0);
	mkd_status_compact_memory(1);
	mkd_assign((&mkd_st.ents), 0);
	mkd_assign((&mkd_st.rej), 0);
	mkd_assign((&mkd_st.cfg), 0);
	mkd_st.hcust = 0;
	mkd_st.nrt = 0;
	if (!kc) {
		mkd_status_owner_stop(mkd_st.pxtr);
		mkd_st.pxtr = NULL;
		mkd_panel_cache_clear();
	}
	{
		SEL rk = MKD_SEL("mkdMenubarStatusRetire");
		if (mkd_assoc(NSApp, rk) == (id)retblk)
			mkd_setassoc(NSApp, rk, 0);
	}
	mkd_st.inst = !ok;
	return ok;
}
static char *
stline(void)
{
	id rs = MC("NSMutableString", "string"), e, nm, it;
	unsigned long i, ne, nr = 0, nrt_ = 0, nrc = 0, nlc = 0;
	size_t k;
	struct entry *d;
	char *res;
	for (i = 0, ne = mkd_count(mkd_st.ents); i < ne; i++) {
		e = mkd_at(mkd_st.ents, i);
		d = DT(e);
		it = eitem(e);
		nrt_ += !!(d->ret || d->lc);
		nlc += !!d->lc;
		if (!d->rast)
			continue;
		++nr, nm = it ? MID(it, "autosaveName") : 0;
		nm = mkd_length(nm) ? nm :
		                       fmt("%llu", (unsigned long long)IDV(e));
		MV1(rs, "appendString:", id,
		    fmt(" %s:%lu/%lu%s", mkd_utf8(nm), d->rnd, d->pub,
		        d->pdr ? "=panel" : (d->dirty ? "*" : "")));
	}
	for (k = 0; k < mkd_st.ninerts; k++)
		nrc += mkd_st.inerts[k].clk && (mkd_st.inerts[k].item || mkd_st.inerts[k].scene);
	return asprintf(&res,
	                "%s status preview %s, hosted=%lu, raster=%lu, "
	                "rasterItems=%s, retired=%lu, pixelRenders=%lu, "
	                "pixelPublishes=%lu, pixelFailures=%lu, "
	                "restricted=%d, directTransport=%d, "
	                "pixelLastResult=%d, retiredClocks=%lu, layouts=%lu, "
	                "moduleHook=%s, bannerHook=%s, bannerPlacements=%lu, "
	                "sourceContexts=0, observers=%lu, lifecycleItems=%lu, "
	                "lifecycleError=%s, skyHits=%lu, menuApps=%d, "
	                "menuDiag=%s.\n",
	                mkd_st.inst ? "PASS:" : "ERROR:",
	                mkd_st.inst ? "on" : "off", ne, nr, mkd_utf8(rs), nrt_,
	                mkd_st.pxr, mkd_st.pxp, mkd_st.pxf,
	                mkd_st.inst ? restr() : 0, mkd_st.pxtr != NULL,
	                (int)mkd_st.pxlast, nrc, mkd_st.nlay, mkd_st.mst,
	                mkd_status_banner_state(),
	                mkd_status_banner_placements(), mkd_st.nobs, nlc,
	                mkd_status_lifecycle_error(),
	                mkd_status_agent_sky_hits(), mkd_status_menus_count(),
	                mkd_status_menus_diag()) < 0 ?
	               NULL :
	               res;
}
static int
retire_prev(void)
{
	SEL rk = MKD_SEL("mkdMenubarStatusRetire");
	void (^lv)(void) = (void (^)(void))mkd_assoc(NSApp, rk);
	return !lv || lv == retblk ? 1 :
	                             (lv(), mkd_assoc(NSApp, rk) != (id)lv);
}
static void
on_win_note(int kind, id w, unsigned long ig)
{
	id me, hd;
	if (!mkd_st.inst || ig != mkd_st.gen)
		return;
	if (kind == 0) {
		int is_mod = IS(w, mkd_st.modhk[MH_TL].type);
		me = mkd_st.mods ? MSG1(id, mkd_st.mods, "objectForKey:", id, w) : nil;
		if (is_mod)
			mod_pop_close(w, 1);
		if (mkd_st.mods)
			mkd_del(mkd_st.mods, w);
		expopen(me, NO);
		if (is_mod)
			mod_reset(w);
		return;
	}
	if (mkd_st.mods && IS(w, mkd_st.modhk[MH_TL].type)) {
		if (!mkd_st.mod_in && MB(w, "isVisible") &&
		    !MSG1(id, mkd_st.mods, "objectForKey:", id, w))
			mod_shown(w);
		else if (kind == 1 && !MB(w, "isVisible"))
			expopen(MSG1(id, mkd_st.mods, "objectForKey:", id, w), NO);
		return;
	}
	if (mkd_status_scene_window(w))
		return sdirty_cb();
	if (!IS(w, objc_getClass(SBW)) || mkd_has(mkd_st.rej, w))
		return;
	if (eby(EB_WN, w, 0))
		return schedlay();
	hd = (id)CFRetain(w);
	rl_run(^{
	  unsigned long bef;
	  if (mkd_st.inst && ig == mkd_st.gen && IS(hd, objc_getClass(SBW)) &&
	      !mkd_has(mkd_st.rej, hd) && !eby(EB_WN, hd, 0)) {
		  bef = mkd_count(mkd_st.ents), host(hd);
		  if (mkd_count(mkd_st.ents) != bef)
			  schedlay();
		  else if (MB(hd, "isVisible"))
			  mkd_add(mkd_st.rej, hd);
	  }
	  CFRelease(hd);
	});
}
/* Keep the retired menu bar's click monitors out of MenuBarAgent.
 * AppKit must own the original block for every accepted registration.
 * Its token can outlive the runtime even after removeMonitor:. */
static id
agent_monitor(id self, SEL cmd, unsigned long long mask, id handler)
{
	IMP next = mkd_st.agent_monitor.original;

	if (mask == 0x2ULL || mask == 0x0200000aULL)
		return nil;
	return ((id (*)(id, SEL, unsigned long long, id))next)(self, cmd, mask,
	                                                       handler);
}

static const char *
set_cmd(const char *path)
{
	static const struct mkd_hook_desc shd[SH_CNT] = {
		HK("NSView", "setNeedsDisplay:", "v20@0:8B16", 0, v_nd),
		HK("NSView", "setNeedsDisplayInRect:", "v48@0:8" DRECT "16", 0,
		   v_ndr),
		HK("NSView", "lockFocus", "v16@0:8", 0, v_lock),
		HK("NSView", "unlockFocus", "v16@0:8", 0, v_unlock),
		HK("NSPopover", "showRelativeToRect:ofView:preferredEdge:",
		   "v64@0:8" DRECT "16@48Q56", 0, v_pop),
		HK("NSMenu", "popUpMenuPositioningItem:atLocation:inView:",
		   "B48@0:8@16{CGPoint=dd}24@40", 0, v_mpop),
		HK("NSStatusItem", "popUpStatusItemMenu:", "v24@0:8@16", 0,
		   popmenu),
		HK("NSStatusItem",
		   "drawStatusBarBackgroundInRect:withHighlight:",
		   "v52@0:8" DRECT "16B48", 0, ibg),
	};
	struct mkd_panel_config pn;
	const char *err, *te;
	id fl, pd, vl, sh, nc = mkd_nc(), ks;
	id wn[4] = { NSWindowWillCloseNotification,
	             NSWindowDidChangeOcclusionStateNotification,
	             NSWindowDidMoveNotification,
	             NSWindowDidResizeNotification };
	unsigned long ig, j, kn;
	Class tim;
	Method tm;
	int i, nhcust, nhbtns, nrest = restr(), hot;
	fl = mkd_path_join(STR(path ? path : ""), "bar.json");
	if ((err = mkd_surface_validate_owner((pd = mkd_surface_read(fl, 0)))))
		return err;
	{
		id cur = mkd_assoc(NSApp, MKD_SEL("mkdMenubarStatusRetire"));
		hot = mkd_st.inst == 1 && (!cur || cur == (id)retblk);
	}
	if (!retire_prev())
		return "ERROR: previous status runtime could not restore its "
		       "items.\n";
	pn = mkd_surface_config(pd);
	vl = mkd_get(pd, "windowlessButtons");
	nhcust = mkd_flag(mkd_get(pd, "customViews")),
	nhbtns = vl ? mkd_flag(vl) : 1;
	hot = hot && mkd_st.hcust == nhcust && mkd_st.hbtns == nhbtns && mkd_st.hrest == nrest;
	if (!hot && !restore(1))
		return "ERROR: native status restoration failed.\n";
	if (!mkd_work_area_notifications(
		    pn.location == MKD_PANEL_LOCATION_TOP ? pn.thickness : 0))
		return "ERROR: native notification work area unavailable.\n";
	mkd_assign((&mkd_st.cfg), pd);
	mkd_st.has_text_color =
		mkd_surface_rgb(mkd_get(pd, "text"), mkd_st.text_color);
	mkd_st.pflt = pn.floating != 0;
	mkd_st.ploc = pn.location;
	if (hot) {
		if (mkd_st.role != 0) {
			if (mkd_st.role == 2) {
				RETAG();
				mkd_status_menus_republish(0);
			}
			mkd_status_compact_memory(1);
			return NULL;
		}
		mkd_status_scene_set_retire(1, sdirty_cb);
		for (j = 0, kn = mkd_count(mkd_st.ents); j < kn; j++)
			DT(mkd_at(mkd_st.ents, j))->has_mod_m = 0;
		for (ks = mkd_map_keys(mkd_st.mods), j = 0, kn = mkd_count(ks);
		     j < kn; j++) {
			mkd_setassoc(mkd_at(ks, j), (&mkd_st.pmkey), nil);
			mod_sync_top_pad(mkd_at(ks, j), 0);
		}
		for (ks = MID(mkd_st.bds, "allObjects"), j = 0, kn = mkd_count(ks);
		     j < kn; j++)
			MV(mkd_at(ks, j), "setNeedsLayout");
		mkd_assign((&mkd_st.psurfs), 0);
		mkd_st.awid = -1;
		mkd_st.sdirty = 1;
		rstpx(0);
		layout();
		return NULL;
	}
	mkd_assign((&mkd_st.ents), mkd_arr());
	if (!mkd_st.prxs) {
		const void *pk = MKD_SEL("mkdMenubarStatusProxies");
		if (!(sh = mkd_assoc(NSApp, pk))) {
			sh = MC("NSMutableSet", "set");
			mkd_setassoc(NSApp, pk, sh);
		}
		mkd_assign((&mkd_st.prxs), sh);
	}
	mkd_st.hcust = nhcust;
	mkd_st.hbtns = nhbtns;
	mkd_st.hrest = nrest;
	mkd_st.pright = mkd_st.awid = -1;
	mkd_st.role = 0;
	if (!objc_getClass("ControlCenterApp.ModuleWindow") &&
	    !objc_getClass("ControlCenterApp.SystemBannerWindow") &&
	    !objc_getClass("SystemBannerUI.SystemBannerWindow")) {
		Class swc = objc_getClass(SBW);
		id ws = NSApp ? MID(NSApp, "windows") : 0;
		int any = 0;
		for (j = 0, kn = mkd_count(ws); j < kn && !any; j++)
			any = (swc && IS(mkd_at(ws, j), swc)) ||
			      mkd_status_scene_window(mkd_at(ws, j));
		if (!any)
			mkd_st.role = objc_getClass(DWIN) ? 2 :
			       objc_getClass("_TtC21NotificationCenterApp13Glo"
			                     "balMargin"
			                     "s") ?
			                             1 :
			                             0;
	}
	if (mkd_st.role == 1)
		goto finish;
	if (mkd_st.role == 2 ||
	    (objc_getClass(DWIN) &&
	     !objc_getClass("ControlCenterApp.ModuleWindow")))
		mkd_hook_admit(
			&mkd_st.agent_monitor, "NSEvent",
			"addGlobalMonitorForEventsMatchingMask:handler:",
			"@32@0:8Q16@?24", 1, 0, (IMP)agent_monitor);
	if (mkd_st.role == 2) {
		mkd_status_banner_install(blocal, bwalk, NULL);
		RETAG();
		mkd_status_menus_start();
		goto finish;
	}
	if ((tim = objc_getClass("TIMPrivate"))) {
		mkd_hook_admit(&mkd_st.timrh, "TIMPrivate",
		                "recreateMenu:", "v24@0:8@?16", 0, 0,
		                (IMP)tim_recreate);
		tm = class_getInstanceMethod(tim, MKD_SEL("menuNeedsUpdate:"));
		if ((te = tm ? method_getTypeEncoding(tm) : NULL) &&
		    (EQ(te, "v24@0:8@16") || EQ(te, "v24@0:8@\"NSMenu\"16")))
			mkd_hook_admit(&mkd_st.timmh, "TIMPrivate",
			                "menuNeedsUpdate:", te, 0, 0,
			                (IMP)tim_needs);
	}
	if (!mkd_st.ancs)
		mkd_st.ancs = (id)CFRetain(mkd_weakmap());
	mkd_hook_table_install(mkd_st.sths, shd, SH_CNT);
	mkd_status_registration_hook();
	set_module_hooks();
	mkd_status_banner_install(blocal, bwalk, bpub);
	mkd_st.inst = 1;
	mkd_status_scene_set_retire(1, sdirty_cb);
	if (mkd_st.hbtns && !restr())
		mkd_status_lifecycle_hook(schedlay, mkd_st.hcust);
	notify_sdirty(&mkd_st.obs, nc,
	              NSApplicationDidChangeScreenParametersNotification, 0);
	notify_sdirty(&mkd_st.obs, mkd_ws_nc(),
	              NSWorkspaceActiveSpaceDidChangeNotification, 0);
	{
		id ws = mkd_ws_nc(), dn = mkd_dnc();
		struct {
			id ctr, name;
			unsigned bit;
			int on;
		} sn[8] = {
			{ ws, NSWorkspaceWillSleepNotification, ST_SLEEP_SYS,
			  1 },
			{ ws, NSWorkspaceScreensDidSleepNotification,
			  ST_SLEEP_SCR, 1 },
			{ ws, NSWorkspaceSessionDidResignActiveNotification,
			  ST_SLEEP_SESS, 1 },
			{ dn, STR("com.apple.screenIsLocked"), ST_SLEEP_LOCK,
			  1 },
			{ ws, NSWorkspaceDidWakeNotification, ST_SLEEP_SYS,
			  0 },
			{ ws, NSWorkspaceScreensDidWakeNotification,
			  ST_SLEEP_SCR, 0 },
			{ ws, NSWorkspaceSessionDidBecomeActiveNotification,
			  ST_SLEEP_SESS, 0 },
			{ dn, STR("com.apple.screenIsUnlocked"), ST_SLEEP_LOCK,
			  0 },
		};
		size_t si;
		for (si = 0; si < LEN(sn); si++) {
			unsigned bit = sn[si].bit;
			int on = sn[si].on;
			addobs(&mkd_st.obs, sn[si].ctr, sn[si].name, 0, 0,
			       ^(id n) {
				 (void)n;
				 if (mkd_st.inst)
					 st_sleep_set(bit, on);
			       });
		}
	}
	mkd_assign((&mkd_st.rej), mkd_weakset());
	ig = mkd_st.gen;
	if (objc_getClass(SBW))
		for (i = 0; i < 4; i++)
			addobs(&mkd_st.obs, nc, wn[i], 0, 0, ^(id n) {
			  on_win_note(i, MID(n, "object"), ig);
			});
	RETAG();
	adopt();
	layout();
finish:
	mkd_st.inst = 1,
	mkd_setassoc(NSApp, MKD_SEL("mkdMenubarStatusRetire"), ((id)retblk));
	mkd_status_compact_memory(1);
	return NULL;
}
static void
close_popups(void)
{
	clear_st_replay();
	mkd_popup_session_cancel(&mkd_st.st_sess, 1);
	close_pops(0);
	close_exp();
	close_mods(nil);
	mkd_status_menus_close();
}
struct cctx {
	const char *cmd, *arg, *rep;
	char *own;
};
static const char *
dispatch_cmd(const char *cm, const char *ag, char **own)
{
	unsigned long i, n;
	unsigned long long idv, sf;
	id e, fr;
	struct entry *d;
	const char *er;
	if (!mkd_unload_rearm_port(&mkd_st.pend, &mkd_st.ctlp, listen))
		return "ERROR: status runtime unloading.\n";
	if (!strncmp(cm, "remote-", 7) && !EQ(cm, "remote-capability") &&
	    mkd_st.pxtr && !mkd_status_owner_receiving(mkd_st.pxtr))
		return "ERROR: direct status session requires its control "
		       "capability.\n";
	if (EQ(cm, "remote-open"))
		return mkd_status_menus_open(ag);
	if (EQ(cm, "remote-close"))
		return mkd_status_menus_close();
	if (EQ(cm, "remote-transport-retry")) {
		if (mkd_st.role == 2) {
			if (mkd_st.inst)
				mkd_status_menus_republish(1);
		} else {
			flush_popup_state(0);
			if (mkd_st.inst)
				schedlay();
		}
		return "PASS: owner publication retry scheduled.\n";
	}
	if (EQ(cm, "remote-pixels-retry") ||
	    EQ(cm, "remote-pixels-retry-all")) {
		int all = EQ(cm, "remote-pixels-retry-all");
		idv = strtoull(ag, NULL, 10);
		for (i = 0, n = mkd_count(mkd_st.ents); mkd_st.inst && i < n; i++) {
			e = mkd_at(mkd_st.ents, i);
			d = DT(e);
			if (!d->rast || (!all && IDV(e) != idv))
				continue;
			DS(&d->px_s);
			d->dirty = YES;
			INVPUB();
			if (!all)
				break;
		}
		return "PASS: rejected status frame scheduled for "
		       "publication.\n";
	}
	if (EQ(cm, "remote-capability")) {
		const char *sp = strchr(ag, ' ');
		char pb[32];
		const char *pt = ag;
		if (sp) {
			size_t pl = (size_t)(sp - ag);
			if (!pl || pl >= sizeof(pb))
				return "ERROR: status capability handshake "
				       "failed.\n";
			memcpy(pb, ag, pl);
			pb[pl] = '\0';
			pt = pb;
		}
		if (!mkd_status_owner_replace(
			    &mkd_st.pxtr, pt, mkd_utf8(mkd_remote_own_port()),
			    ^(const char *v, const char *vl) {
			      mkd_menubar_status_call(v, vl);
			    }))
			return "ERROR: status capability handshake failed.\n";
		mkd_status_retry_cancel(&mkd_st.pxret);
		mkd_st.pright = -1;
		rstpx(1);
		if (sp && sp[1])
			return (er = set_cmd(sp + 1)) ? er : (*own = stline());
		if (mkd_st.inst) {
			if (mkd_st.role == 2) {
				mkd_status_menus_republish(0);
			} else {
				flush_popup_state(0);
				mkd_status_banner_republish();
				INVPUB();
			}
		}
		return "PASS: status pixel and control capabilities bound.\n";
	}
	if (EQ(cm, "remote-status-layout")) {
		aplay(STR(ag));
		return "PASS: panel layout applied.\n";
	}
	if (EQ(cm, "remote-banner-slots")) {
		mkd_status_banner_apply_slots(ag);
		return "PASS: banner slots applied.\n";
	}
	if (EQ(cm, "remote-ax"))
		return remax(ag);
	if (EQ(cm, "remote-input"))
		return remin(ag);
	if (EQ(cm, "remote-pixels-released"))
		return sscanf(ag, "%llu %llu", &idv, &sf) != 2 ?
		               "ERROR: malformed remote-pixels-released.\n" :
		       mkd_st.inst && (e = eby(EB_ID, 0, idv)) && (d = DT(e))->rast &&
		                       d->rel_s &&
		                       IOSurfaceGetID(d->rel_s) == sf ?
		               (mkd_status_canvas_recycle(&d->cvs, d->rel_s),
		                DS(&d->rel_s),
		                "PASS: released frame recycled.\n") :
		               "PASS: released frame not held.\n";
	if (EQ(cm, "remote-popup-close")) {
		close_popups();
		return "PASS: status popups closed.\n";
	}
	if (EQ(cm, "remote-layout"))
		return mkd_kind(((fr = mkd_remote_decode(STR(ag)))),
		                 "NSArray") ?
		               (aslay(fr), "PASS: source layout applied.\n") :
		               "ERROR: malformed source layout.\n";
	if (EQ(cm, "inspect"))
		return (*own = inv());
	if (EQ(cm, "verify"))
		return (*own = stline());
	if (EQ(cm, "restore"))
		return er = retire_prev() && restore(0) ?
		                    "PASS: status preview removed; native "
		                    "status items restored.\n" :
		                    "ERROR: native status restoration failed; "
		                    "windowless items retained.\n",
		       retire(), er;
	if (EQ(cm, "refresh"))
		return !mkd_st.inst ? "ERROR: status preview off.\n" :
		       mkd_st.role  ? (*own = stline()) :
		               (adopt(), layout(), (*own = stline()));
	if (EQ(cm, "set"))
		return (er = set_cmd(ag)) ? er : (*own = stline());
	return "ERROR: unknown status preview command.\n";
}
static void
answer(void *ctx)
{
	struct cctx *c = ctx;
	void *pool = objc_autoreleasePoolPush();
	c->rep = dispatch_cmd(c->cmd, c->arg, &c->own);
	objc_autoreleasePoolPop(pool);
}
const char *
mkd_menubar_status_call(const char *cmd, const char *arg)
{
	struct cctx c = { cmd, arg ? arg : "", NULL, NULL };
	const char *rep;
	if (mkd_mainthread())
		answer(&c);
	else
		dispatch_sync_f(dispatch_get_main_queue(), &c, answer);
	rep = mkd_command_reply(
		"status",
		c.rep ? c.rep : "ERROR: status runtime returned no reply.\n");
	free(c.own);
	return rep;
}
static int
ready(void)
{
	size_t i, n, cnt = 0;
	char pfx[128];
	void *pool;
	id all, t;
	Class *ls;
	unsigned long tot, k;
	if (mkd_st.inst || mkd_st.pxtr ||
	    mkd_popup_session_active(&mkd_st.st_sess) || mkd_st.obs ||
	    mkd_st.sobs || mkd_st.sc_tmr || mkd_st.ninerts ||
	    mkd_st.clk_tmr || mkd_st.clk_susp || mkd_st.kcls ||
	    mkd_st.mod_sw_tmr || mkd_st.dyn_tmr || mkd_st.mod_held ||
	    mkd_st.held_menus || mkd_st.held_item)
		return 0;
	for (i = 0; i < 4; i++)
		if (mkd_st.ph_tmrs[i].tmr || mkd_st.ph_tmrs[i].wk)
			return 0;
	mkd_status_compact_cancel();
	unhookall(1);
	for (i = 0; i < SH_CNT; i++)
		if (mkd_st.sths[i].method ||
		    (i < MH_CNT && mkd_st.modhk[i].hooked) ||
		    (i < BH_CNT && mkd_st.bdhk[i].hooked) ||
		    (i < EH_CNT && mkd_st.exphk[i].hooked))
			return 0;
	if (mkd_st.agent_monitor.method || mkd_st.gmon_hook.method ||
	    mkd_st.timrh.method || mkd_st.timmh.method || mkd_st.nobs ||
	    mkd_st.obs_all || mkd_st.bds || mkd_st.pops || mkd_st.exp_wins ||
	    !mkd_popup_session_ready(&mkd_st.st_sess) || mkd_st.st_cur_e ||
	    mkd_st.st_cur_m || mkd_st.st_pend_e || mkd_st.st_pend_m ||
	    mkd_st.st_replay.entry || mkd_st.st_replay.pending ||
	    mkd_st.e_live || mkd_st.a_live || mkd_st.g_live ||
	    !mkd_status_agent_ready() || !mkd_status_banner_ready() ||
	    !mkd_status_model_ready() || !mkd_status_lifecycle_ready() ||
	    !mkd_status_registration_ready() || !mkd_status_menus_ready() ||
	    !mkd_work_area_ready())
		return 0;
	if (mkd_st.prxs) {
		pool = objc_autoreleasePoolPush();
		n = (size_t)snprintf(pfx, sizeof(pfx), "%s_",
		                     STATUS_CLASS_NAME);
		all = MID(mkd_st.prxs, "allObjects");
		tot = mkd_count(all);
		if (tot && !(ls = malloc(tot * sizeof(*ls)))) {
			objc_autoreleasePoolPop(pool);
			return 0;
		}
		for (k = 0; k < tot; k++)
			if (!strncmp(class_getName(
					     (Class)(t = mkd_at(all, k))),
			             pfx, n)) {
				ls[cnt++] = (Class)t;
				MV1(mkd_st.prxs, "removeObject:", id, t);
			}
		mkd_assign((&mkd_st.prxs), 0);
		objc_autoreleasePoolPop(pool);
		for (i = 0; i < cnt; i++)
			objc_disposeClassPair(ls[i]);
		if (tot)
			free(ls);
	}
	{
		SEL rk = MKD_SEL("mkdMenubarStatusRetire");
		if (mkd_assoc(NSApp, rk) == (id)retblk)
			mkd_setassoc(NSApp, rk, 0);
	}
	mkd_st.e_cls ? objc_disposeClassPair(mkd_st.e_cls) : (void)0,
		mkd_st.a_cls ? objc_disposeClassPair(mkd_st.a_cls) : (void)0,
		mkd_st.g_cls ? objc_disposeClassPair(mkd_st.g_cls) : (void)0;
	mkd_st.e_cls = mkd_st.a_cls = mkd_st.g_cls = Nil;
	mkd_st.e_off = 0;
	mkd_assign((&mkd_st.ancs), 0);
	mkd_assign((&mkd_st.ents), 0);
	mkd_assign((&mkd_st.rej), 0);
	mkd_assign((&mkd_st.cfg), 0);
	mkd_assign((&mkd_st.psurfs), 0);
	mkd_assign((&mkd_st.ppop_msg), 0);
	DS(&mkd_st.sctx);
	free(mkd_st.rts);
	mkd_st.rts = NULL;
	mkd_st.nrt = mkd_st.crt = 0;
	mkd_status_lifecycle_clear();
	return 1;
}
static void
retire(void)
{
	if (!mkd_st.inst || restore(0)) {
		mkd_status_compact_cancel();
		mkd_unload_later((const void *)&mkd_menubar_status_call,
		                 mkd_st.ctlp, mkd_calls(), ready,
		                 &mkd_st.pend);
	}
}
__attribute__((constructor)) static void
listen(void)
{
	mkd_st.ctlp = mkd_menu_control_listen((const void *)&listen,
	                                mkd_menubar_status_call);
}
