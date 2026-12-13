#include <CoreText/CoreText.h>
#include <dispatch/dispatch.h>
#include <limits.h>
#include <math.h>
#include <objc/message.h>
#include <ptrauth.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "../asset-path.h"
#include "../dock/frame.h"
#include "../menubar/panel-geometry.h"
#include "../objc-hook.h"
#include "../objc.h"
#include "../menubar/spaces.h"
#include "../menubar/surface.h"
#include "clock-line.h"
#include "clock-renderer.h"
#include "dock-items.h"
#include "presentation-cache.h"
#include "preview.h"
#include "row-geometry.h"
#include "task-applet.h"

extern id NSApp, NSAccessibilityGroupRole, NSAccessibilityStaticTextRole,
	NSInvalidArgumentException, NSCurrentLocaleDidChangeNotification,
	NSSystemTimeZoneDidChangeNotification,
	NSSystemClockDidChangeNotification, NSWorkspaceDidWakeNotification,
	NSRunLoopCommonModes,
	NSApplicationDidChangeScreenParametersNotification;
extern const id kCAGravityResize;
typedef struct mak4_panel_geometry PG;
typedef struct mak4_clock_renderer CR;
typedef struct objc_object *__attribute__((NSObject)) WK;
typedef unsigned long UL;
struct md {
	IMP f;
	const char *s;
};
struct cvd {
	CR *r;
	double rsc, csc, cch, cbot;
	UL gen, cgen;
	CGImageRef img;
	id ct, cd;
	CGSize csz;
};
struct pvd {
	WK wk;
	id mod, tsk, ast, dp, dt, err, cv, bgl, cfg, cel, sub, mar_dir;
	struct mak4_panel_insets mar;
	CR ck;
	struct mak4_clock_label clbl;
	struct mak4_row_cache row;
	PG g;
	double gw, gh, bgsc, cend, ms, mend, ss, sw, tr, rsc;
	CGImageRef bg;
	CGSize bgsz;
	CGRect bgr;
	void (^tcb)(void);
	UL cgen;
	int gv, chr, dbg, cd, fits, cf, on, ck_in, mar_bot, a_tsk, a_clk;
};
static Class cvc, pvc;
static ptrdiff_t cvo, pvo, wbo;
#define CV(o) ((struct cvd *)((char *)(o) + cvo))
#define PV(o) ((struct pvd *)((char *)(o) + pvo))
#define S(n) sel_registerName(n)
#define Q(n) sel_isEqual(c, S(n))
#define NSV CLS("NSView")
#define S1(o, m, v) MV1(o, m, id, v)
#define SB(o, m, v) MV1(o, m, BOOL, v)
#define SF(o, m, v) MV1(o, m, CGFloat, v)
#define G(d, k) mak4_get(d, k)
#define A(p, v) mak4_assign(p, v)
#define C(p, v) mak4_assign_copy(p, v)
#define IF(c, a) ((c) ? (void)(a) : (void)0)
#define RETV(c) \
        if (c)  \
        return
#define RET(c, v) \
        if (c)    \
        return (v)
#define REP(i, n) for ((i) = 0; (i) < (n); (i)++)
#define FN(r, n, a, ...)    \
        r n a               \
        {                   \
                __VA_ARGS__ \
        }
#define DSP(o) SB(o, "setNeedsDisplay:", YES)
#define LAY(o) SB(o, "setNeedsLayout:", YES)
#define INV(o) MV(o, "invalidateIntrinsicContentSize")
#define ADD(p, v) S1(p, "addSubview:", v)
#define REM(v) IF(v, MV(v, "removeFromSuperview"))
#define RIMG(p) IF(p, (CGImageRelease(p), (p) = 0))
#define SUB(a, b) MSG1(id, a, "stringByAppendingPathComponent:", id, STR(b))
#define RC(x, y, w, h) CGRectMake(x, y, w, h)
#define WRC(a, bot)                                                           \
        RC(CGRectGetMinX(a), (bot) ? CGRectGetMinY(a) : CGRectGetMaxY(a) - h, \
           (a).size.width, h)
#define FR(o) mak4_frame(o)
#define BN(o) mak4_bounds(o)
#define SFR(o, r) mak4_setframe(o, r)
#define REQ(a, b) CGRectEqualToRect(a, b)
#define SEQ(a, b) CGSizeEqualToSize(a, b)
#define LR(o) MID(o, "layer")
#define MQ dispatch_get_main_queue()
#define WHT MC("NSColor", "whiteColor")
#define CF(p) CFRelease(p)
#define WL(w) wbox_load(w)
#define WR(w) (mak4_rel((id)(w)), (w) = NULL)
#define MEQ mak4_eq
#define TXB mak4_tx_begin()
#define TXE mak4_tx_commit()
#define NLA mak4_no_layer_actions()
#define BCK(o, s) mak4_backing_scale(o, s)
#define CKB(k) mak4_clock_build(k, NAN)
#define MFNT(z) \
        (CTFontRef) MSG1(id, CLS("NSFont"), "menuBarFontOfSize:", CGFloat, z)
#define RAISE(m) mak4_raise(NSInvalidArgumentException, m)
#define E(f, s) { (IMP)(f), s }

FN(
	static Class, dcls,
	(const char *nm, size_t sz, const struct md *m, size_t n,
	 ptrdiff_t *off),
	Class c = mak4_define_class("NSView", nm, sz, 0, 0, off);
	size_t i; const char *s, *p, *e; char b[64], enc[48];
	for (i = 0; c && i < n; i++) {
		s = m[i].s, e = strchr(s, '|');
		IF(e, (memcpy(enc, s, (size_t)(e - s)), enc[e - s] = 0));
		for (s = e ? e + 1 : s; *s; s = *p ? p + 1 : p)
			p = strchr(s, ' '), p = p ? p : s + strlen(s),
			memcpy(b, s, (size_t)(p - s)), b[p - s] = 0,
			mak4_class_method(c, b, m[i].f, e ? enc : 0);
	} return c;)
FN(static void, setl, (id l, CGImageRef i, double s),
   S1(l, "setContents:", (id)i);
   IF(i, (SF(l, "setContentsScale:", s),
          S1(l, "setContentsGravity:", kCAGravityResize)));)
FN(static id, tmr, (double d, void (^b)(id)),
   id r = MC("NSRunLoop", "mainRunLoop"),
   t = MSG3(id, CLS("NSTimer"), "timerWithTimeInterval:repeats:block:", double,
            d, BOOL, NO, void (^)(id), b);
   return IF(d >= 1.0, MV1(t, "setTolerance:", double, 0.25)),
          MV2(r, "addTimer:forMode:", id, t, id, NSRunLoopCommonModes), t;)
FN(static BOOL, vbool, (id o, SEL c), struct pvd *s;
   RET(Q("wantsUpdateLayer"), YES);
   RET(Q("isOpaque") || Q("isAccessibilityElement"), NO); s = PV(o);
   return (Q("contentFits") ? s->fits :
           Q("drawsChrome") ? s->chr :
                              s->dbg) != 0;)
FN(static BOOL, ryes1, (id s, SEL c, id e), return (void)s, (void)c, (void)e,
   YES;)
FN(static id, rnil1, (id s, SEL c, CGPoint p), return (void)s, (void)c,
   (void)p, (id)0;)
FN(static id, cinit, (id o, SEL c, CGRect f),
   IF((o = MSUPER1(id, o, NSV, c, CGRect, f)),
      (SB(o, "setWantsLayer:", YES),
       MV1(o, "setLayerContentsRedrawPolicy:", long, 1)));
   return o;)
FN(static void, vsz, (id o, SEL c, CGSize z),
   MSUPER1(void, o, NSV, c, CGSize, z);
   object_getClass(o) == cvc ? DSP(o) : LAY(o);)
struct cv_cache_entry {
	CGSize sz;
	double sc, cch, cbot;
	id ct, cd;
	void *font;
	CGColorRef fg;
	CGImageRef img;
};
static struct cv_cache_entry cv_cache[2];
static size_t cv_cache_n;

static void
cv_cache_clear(void)
{
	size_t i;
	for (i = 0; i < cv_cache_n; i++) {
		IF(cv_cache[i].ct, CFRelease(cv_cache[i].ct));
		IF(cv_cache[i].cd, CFRelease(cv_cache[i].cd));
		IF(cv_cache[i].font, CFRelease(cv_cache[i].font));
		IF(cv_cache[i].fg, CGColorRelease(cv_cache[i].fg));
		IF(cv_cache[i].img, CGImageRelease(cv_cache[i].img));
	}
	memset(cv_cache, 0, sizeof(cv_cache));
	cv_cache_n = 0;
}

static CGImageRef
cv_cache_get(const CR *r, CGSize sz, double sc, id ts, id ds)
{
	size_t i;
	struct cv_cache_entry e;
	for (i = cv_cache_n; i-- > 0;) {
		e = cv_cache[i];
		if (SEQ(e.sz, sz) && e.sc == sc && e.cch == r->contentHeight &&
		    e.cbot == r->contentBottom && MEQ(e.ct, ts) &&
		    MEQ(e.cd, ds) &&
		    (e.font == r->font ||
		     (e.font && r->font && CFEqual(e.font, r->font))) &&
		    (e.fg == r->foreground ||
		     (e.fg && r->foreground &&
		      CGColorEqualToColor(e.fg, r->foreground)))) {
			memmove(&cv_cache[i], &cv_cache[i + 1],
			        (cv_cache_n - i - 1) * sizeof(e));
			cv_cache[cv_cache_n - 1] = e;
			return CGImageRetain(e.img);
		}
	}
	return 0;
}

static void
cv_cache_put(const CR *r, CGSize sz, double sc, id ts, id ds, CGImageRef img)
{
	struct cv_cache_entry e;
	if (!img)
		return;
	if (cv_cache_n == 2) {
		e = cv_cache[0];
		IF(e.ct, CFRelease(e.ct));
		IF(e.cd, CFRelease(e.cd));
		IF(e.font, CFRelease(e.font));
		IF(e.fg, CGColorRelease(e.fg));
		IF(e.img, CGImageRelease(e.img));
		memmove(&cv_cache[0], &cv_cache[1], 1 * sizeof(e));
		cv_cache_n--;
	}
	e.sz = sz;
	e.sc = sc;
	e.cch = r->contentHeight;
	e.cbot = r->contentBottom;
	e.ct = ts ? (id)CFStringCreateCopy(0, (CFStringRef)ts) : 0;
	e.cd = ds ? (id)CFStringCreateCopy(0, (CFStringRef)ds) : 0;
	e.font = r->font ? (void *)CFRetain(r->font) : 0;
	e.fg = r->foreground ? CGColorRetain(r->foreground) : 0;
	e.img = CGImageRetain(img);
	cv_cache[cv_cache_n++] = e;
}

static void
cv_v(id o, SEL c)
{
	struct cvd *s = CV(o);
	id l, ts, ds;
	CGRect b;
	double sc;
	size_t pw, ph;
	CGContextRef ctx;
	if (Q("dealloc"))
		RIMG(s->img), A(&s->ct, 0), A(&s->cd, 0),
			MSUPER(void, o, NSV, c);
	else if (Q("viewDidChangeBackingProperties"))
		MSUPER(void, o, NSV, c), DSP(o);
	else if ((l = LR(o))) {
		b = BN(o);
		if (!s->r || !s->r->enabled || b.size.width <= 0 ||
		    b.size.height <= 0) {
			RIMG(s->img), A(&s->ct, 0), A(&s->cd, 0);
			TXB, S1(l, "setContents:", 0), TXE;
			return;
		}
		sc = BCK(o, s->rsc);
		ts = s->r->timeText ? (id)s->r->timeText : STR("");
		ds = s->r->dateText ? (id)s->r->dateText : STR("");
		if (!(s->img && SEQ(s->csz, b.size) && s->csc == sc &&
		      s->cgen == s->gen && s->cch == s->r->contentHeight &&
		      s->cbot == s->r->contentBottom && MEQ(s->ct, ts) &&
		      MEQ(s->cd, ds))) {
			RIMG(s->img);
			if (!(s->img = cv_cache_get(s->r, b.size, sc, ts,
			                            ds))) {
				pw = (size_t)ceil(b.size.width * sc);
				ph = (size_t)ceil(b.size.height * sc);
				if (pw && ph &&
				    (ctx = mak4_frame_context(pw, ph))) {
					CGContextScaleCTM(ctx, sc, sc);
					mak4_clock_draw(s->r, ctx, b, b, 0);
					s->img = CGBitmapContextCreateImage(
						ctx);
					CGContextRelease(ctx);
					cv_cache_put(s->r, b.size, sc, ts, ds,
					             s->img);
				}
			}
			C(&s->ct, ts), C(&s->cd, ds), s->csz = b.size,
						      s->csc = sc;
			s->cgen = s->gen, s->cch = s->r->contentHeight;
			s->cbot = s->r->contentBottom;
		}
		TXB, S1(l, "setActions:", NLA), setl(l, s->img, sc), TXE;
	}
}
FN(Class, mak4_panel_clock_view_class, (void),
   static const struct md
           ms[] = { E(cinit, "initWithFrame:"), E(rnil1, "hitTest:"),
                    E(vbool,
                      "B@:|isAccessibilityElement isOpaque wantsUpdateLayer"),
                    E(vsz, "setFrameSize:"),
                    E(cv_v, "v@:|dealloc viewDidChangeBackingProperties "
                            "updateLayer") };
   IF(!cvc, cvc = dcls("MAK4PanelClockView", sizeof(struct cvd), ms, 5, &cvo));
   return cvc;)
FN(static void, pmar,
   (const char *d, const char *loc, struct mak4_panel_insets *o),
   char err[1024] = { 0 };
   double f[4]; IF(!mak4_panel_margins_err(d, loc, f, err, sizeof(err)),
                   RAISE(err[0] ? err : "Panel margins error"));
   o->left = (int)lround(f[0]), o->top = (int)lround(f[1]);
   o->right = (int)lround(f[2]), o->bottom = (int)lround(f[3]);)
FN(static id, asub, (id r, const char *ro, const char *fb), char d[PATH_MAX];
   const char *fs = r ? MSG(const char *, r, "fileSystemRepresentation") : 0;
   return mak4_asset_dir(fs, ro, d, sizeof(d)) ? STR(d) : SUB(r, fb);)
static void
wbox_dealloc(id self, SEL cmd)
{
	struct mak4_weak **sl = (struct mak4_weak **)((char *)self + wbo);
	if (*sl)
		mak4_weak_release(*sl), *sl = NULL;
	MSUPER(void, self, NSV == Nil ? 0 : CLS("NSObject"), cmd);
}
static WK
wbox_new(id target)
{
	static const struct mak4_method_desc ms[] = {
		{ "dealloc", (IMP)wbox_dealloc, "v16@0:8" },
	};
	static Class cls;
	struct mak4_weak *w;
	id b;
	if (!cls)
		cls = mak4_define_class("NSObject", "MAK4PVWeakBox", sizeof(w),
		                        ms, 1, &wbo);
	if (!cls || !(w = mak4_weak_new(target)))
		return NULL;
	if (!(b = MID((id)cls, "new")))
		return mak4_weak_release(w), NULL;
	*(struct mak4_weak **)((char *)b + wbo) = w;
	return (WK)b;
}
static id
wbox_load(WK b)
{
	return b ? mak4_weak_load(*(struct mak4_weak **)((char *)b + wbo)) : 0;
}
static void pv_hub_add(id o);
static void pv_hub_del(id o);

static void
pv_clock_apply_style(struct pvd *s)
{
	id fv = s->cfg ? G(s->cfg, "fontSize") : 0;
	id fg = s->cfg ? mak4_surface_color(G(s->cfg, "text"), WHT) : WHT;
	double z = fmin(fmax(fv ? mak4_double(fv) : 14, 8), 32);

	mak4_clock_set_font(&s->ck, MFNT(z));
	mak4_clock_set_foreground(&s->ck, MSG(CGColorRef, fg, "CGColor"));
}

static void
pv_clock_ensure(id o)
{
	struct pvd *s = PV(o);
	id el, cv;

	RETV(!s->chr || s->cv);
	if (!s->ck_in)
		mak4_clock_init(&s->ck), s->ck_in = 1;
	s->ck.enabled = 1;
	pv_clock_apply_style(s);
	el = MC("NSAccessibilityElement", "new"), A(&s->cel, el), CF(el);
	S1(el, "setAccessibilityRole:", NSAccessibilityStaticTextRole);
	S1(el, "setAccessibilityLabel:", STR("Clock"));
	S1(el, "setAccessibilityParent:", o);
	cv = MID((id)mak4_panel_clock_view_class(), "new");
	A(&s->cv, cv), CF(cv);
	CV(cv)->r = &s->ck, CV(cv)->rsc = s->rsc;
	ADD(o, cv);
	CKB(&s->ck);
	CV(cv)->gen++, DSP(cv);
	s->a_clk = -1;
}

static void
pv_clock_teardown(id o)
{
	struct pvd *s = PV(o);

	pv_hub_del(o);
	if (s->cv) {
		CV(s->cv)->r = 0;
		REM(s->cv);
		A(&s->cv, 0);
	}
	A(&s->cel, 0);
	if (s->ck_in) {
		mak4_clock_destroy(&s->ck);
		s->ck_in = 0;
	}
	mak4_panel_clock_label_clear(&s->clbl);
	s->cf = 0;
	s->a_clk = -1;
}

static id
pinit(id o, SEL c, id root, id mod)
{
	static id fpc, fic;
	struct pvd *s;
	id t, fp, im;
	void (^af)(id) = ^(id err) {
	  id ld = err ? MID(err, "localizedDescription") : 0;
	  fprintf(stderr, "Panel action: %s\n",
		  ld ? mak4_cstr(ld) : "unknown");
	};
	RET(((void)c, !(o = cinit(o, S("initWithFrame:"), RC(0, 0, 800, 24)))),
	    0);
	s = PV(o), s->wk = wbox_new(o);
	A(&s->mod, mod), A(&s->dp, asub(root, "panel", "assets/panel"));
	A(&s->ast, s->dp), A(&s->dt, asub(root, "tasks", "assets/tasks"));
	pmar(mak4_utf8(s->ast), "top", &s->mar);
	A(&s->mar_dir, s->ast), s->mar_bot = 0;
	if (mod) {
		id tc = (id)mak4_task_applet_class();
		id cf = SUB(asub(root, "tray", "assets/tray"), "colors");
		id idir = asub(root, "icons", "assets/icons");
		fp = SUB(idir, "places/start-here-kde/64.png");
		if (!fic || !MEQ(fpc, fp)) {
			static const char *const fs[3] = {
				"places/start-here-kde/64.png",
				"places/start-here-kde/48.png",
				"places/start-here-kde/256.png"
			};
			int fi;

			im = 0;
			for (fi = 0; fi < 3 && !im; fi++)
				im = MSG1(id, MID(CLS("NSImage"), "alloc"),
				          "initWithContentsOfFile:", id,
				          SUB(idir, fs[fi]));
			A(&fic, im), mak4_rel(im), C(&fpc, fp);
		}
		t = MSG2(id, MID(tc, "alloc"), "initWithAssets:model:", id,
		         s->dt, id, mod);
		A(&s->tsk, t), mak4_rel(t), S1(t, "setFinderIcon:", fic);
		S1(t, "setColorsFile:", cf),
			MV1(t, "setActivationFailed:", void (^)(id), af);
		ADD(o, t), S1(t, "setItems:", MID(mod, "items"));
	}
	s->chr = s->dbg = 1, s->a_tsk = s->a_clk = -1;
	S1(o, "setAccessibilityRole:", NSAccessibilityGroupRole);
	return S1(o, "setAccessibilityLabel:", STR("Panel preview")), o;
}
FN(static id, pgid, (id o, SEL c), struct mak4_space_target t = { 0 }; id w;
   RET(Q("taskApplet"), PV(o)->tsk);
   RET(Q("surfaceConfiguration"), PV(o)->cfg); w = MID(o, "window");
   mak4_space_binding(w, &t);
   RET(t.space && (!w || !MB(w, "isOnActiveSpace")), MC("NSArray", "array"));
   return MSUPER(id, o, NSV, c);)
FN(static CGFloat, pgf, (id o, SEL c),
   return Q("menuStart") ? PV(o)->ms : PV(o)->tr;)
FN(static CGRect, ptf, (id o, SEL c), id t = PV(o)->tsk;
   return (void)c, t &&MID(t, "superview") ? FR(t) : CGRectZero;)
FN(
	static void, psf, (id o, SEL c, CGFloat v), struct pvd *s = PV(o);
	double *sl; if (Q("setRenderingScale:")) {
		IF(v != 0 && v != 1 && v != 2,
		   RAISE("Invalid rendering scale"));
		IF(s->rsc != v,
		   (s->rsc = v, IF(s->cv, (CV(s->cv)->rsc = v, DSP(s->cv))),
		    LAY(o), IF(s->tsk, SF(s->tsk, "setRenderingScale:", v))));
		return;
	} sl = Q("setMenuEnd:")          ? &s->mend :
	            Q("setStatusStart:") ? &s->ss :
	                                   &s->sw;
	IF(*sl != v, (*sl = v, LAY(o)));)
static void
psb(id o, SEL c, BOOL v)
{
	struct pvd *s = PV(o);
	int ic = Q("setDrawsChrome:"), b = v != 0;

	if (ic) {
		s->chr = b;
		if (!b)
			pv_clock_teardown(o);
		else if (s->on)
			pv_clock_ensure(o), pv_hub_add(o);
	}
	if (s->dbg != b)
		s->dbg = b, RIMG(s->bg), LAY(o), DSP(o);
	if (ic)
		INV(o), LAY(o), DSP(o);
}
static void
pso(id o, SEL c, id val)
{
	struct pvd *s = PV(o);
	id p, ta, ckv;
	int bot;

	if (Q("setTrayChanged:")) {
		mak4_assign_block(&s->tcb, val);
		return;
	}
	RETV(MEQ(s->cfg, val));
	bot = mak4_eqs(G(val, "location"), "bottom");
	p = G(val, "panelAssets"), p = p ? p : s->dp;
	if (!MEQ(s->mar_dir, p) || s->mar_bot != bot) {
		pmar(mak4_utf8(p), bot ? "bottom" : "top", &s->mar);
		A(&s->mar_dir, p);
		s->mar_bot = bot;
	}
	ta = G(val, "taskAssets");
	IF(s->tsk, S1(s->tsk, "setAssetsDirectory:", ta ? ta : s->dt));
	IF(s->tsk, MV1(s->tsk, "setTopEdge:", BOOL, !bot));
	A(&s->ast, p), C(&s->cfg, val);
	if ((ckv = G(val, "clock"))) {
		int want = mak4_flag(ckv);

		if (s->chr != want) {
			s->chr = want;
			if (!want)
				pv_clock_teardown(o);
			else if (s->on)
				pv_clock_ensure(o), pv_hub_add(o);
		}
	}
	if (s->cv) {
		pv_clock_apply_style(s);
		mak4_clock_formats_clear(&s->ck.formats);
		CKB(&s->ck);
		CV(s->cv)->gen++, DSP(s->cv);
	}
	s->gv = 0, RIMG(s->bg), INV(o), LAY(o), DSP(o);
}
static const struct mak4_row_cache *
pmeas(id o, PG *go)
{
	struct pvd *s = PV(o);
	PG *g = &s->g;
	CR *ck = &s->ck;
	CGRect b = BN(o);
	double w = b.size.width, h = b.size.height, ch, l, r, mw;
	struct mak4_row_widths rw = { 0 };
	CGSize sz, cur;
	if (!s->gv || s->gw != w || s->gh != h) {
		struct mak4_panel_config c = mak4_surface_config(
			s->cfg ? s->cfg : MC("NSDictionary", "dictionary"));
		struct mak4_panel_rect d = { 0, 0, (int)lround(w),
		                             (int)fmax(900, (int)h * 2) };
		int gap = (int)round(MAK4_PANEL_FLOATING_GAP * c.floatingness);
		c.thickness = (int)lround(h) - (c.floating ? 2 * gap : 0);
		*g = mak4_panel_layout(c, d, 0, s->mar, 0);
		s->gw = w, s->gh = h, s->gv = 1;
	}
	if (s->chr) {
		pv_clock_ensure(o);
		ch = h - g->content.top - g->content.bottom;
		if (s->cv && (ck->contentHeight != ch ||
		              ck->contentBottom != g->content.bottom))
			ck->contentBottom = g->content.bottom,
			IF(ck->contentHeight != ch,
			   (ck->contentHeight = ch, CKB(ck))),
			DSP(s->cv);
	}
	if (s->tsk)
		cur = sz = FR(s->tsk).size,
		SF(s->tsk, "setLauncherInset:", g->content.top - g->frame.y),
		IF((sz.height = g->frame.h) != cur.height,
		   MV1(s->tsk, "setFrameSize:", CGSize, sz));
	*go = *g, l = g->content.left, r = w - g->content.right;
	rw.tasks =
		s->tsk ? MSG(CGSize, s->tsk, "intrinsicContentSize").width : 0;
	rw.clock = s->chr && s->cv ? ck->content.width : 0;
	rw.menu = s->mend > l ? s->mend - l : 0;
	rw.status = s->sw > 0 ? s->sw : s->ss > 0 && s->ss < r ? r - s->ss : 0;
	mw = s->tsk ? MD(s->tsk, "minimumContentWidth") : 0;
	return mak4_row_get(&s->row, w - l - g->content.right, rw, mw);
}
FN(static CGSize, pintr, (id o, SEL c), PG g;
   const struct mak4_row_cache *r = pmeas(o, &g);
   return (void)c,
          CGSizeMake(ceil(r->required) + g.content.left + g.content.right,
                     BN(o).size.height);)
struct pv_sub {
	struct pv_sub *next;
	id view_ptr;
	WK wk;
};
static struct {
	struct pv_sub *subs;
	id min, obs[4];
	int cd;
} pv_hub;

static void
pv_tick_one(id o)
{
	struct pvd *s = PV(o);

	RETV(!s->chr || !s->cv);
	CKB(&s->ck);
	DSP(s->cv);
	INV(o);
	LAY(o);
}

static void pv_hub_tick_all(int reset_fmt);

static void
pv_hub_arm(void)
{
	double now, dl;

	IF(pv_hub.min, (MV(pv_hub.min, "invalidate"), A(&pv_hub.min, 0)));
	RETV(!pv_hub.subs);
	now = MD(MC("NSDate", "date"), "timeIntervalSince1970");
	dl = fmax(0.05, 60 - fmod(now, 60));
	A(&pv_hub.min, tmr(dl, ^(id t) {
	  (void)t;
	  pv_hub_tick_all(0);
	}));
}

static void
pv_hub_tick_all(int reset_fmt)
{
	struct pv_sub *it;
	id u;
	for (it = pv_hub.subs; it; it = it->next) {
		if (!(u = WL(it->wk)))
			continue;
		if (PV(u)->on && PV(u)->chr && PV(u)->cv) {
			if (reset_fmt)
				mak4_clock_formats_clear(&PV(u)->ck.formats);
			pv_tick_one(u);
		}
		CF(u);
	}
	pv_hub_arm();
}

static void
pv_hub_add(id o)
{
	struct pvd *s = PV(o);
	struct pv_sub *sub, *it;
	id ns[4] = { NSCurrentLocaleDidChangeNotification,
	             NSSystemTimeZoneDidChangeNotification,
	             NSSystemClockDidChangeNotification,
	             NSWorkspaceDidWakeNotification };
	id mq = MC("NSOperationQueue", "mainQueue");
	void (^op)(id) = ^(id note) {
	  (void)note;
	  if (!pv_hub.cd && pv_hub.subs) {
		  pv_hub.cd = 1;
		  dispatch_async(MQ, ^{
		    pv_hub.cd = 0;
		    if (pv_hub.subs)
			    cv_cache_clear(), pv_hub_tick_all(1);
		  });
	  }
	};
	UL i;

	for (it = pv_hub.subs; it; it = it->next)
		RETV(it->view_ptr == o);
	if (!(sub = calloc(1, sizeof(*sub))))
		return;
	sub->view_ptr = o;
	sub->wk = (WK)CFRetain((CFTypeRef)s->wk);
	sub->next = pv_hub.subs;
	pv_hub.subs = sub;
	if (!pv_hub.obs[0])
		REP(i, 4)
	A(&pv_hub.obs[i],
	  mak4_addobs(i < 3 ? mak4_nc() : mak4_ws_nc(), ns[i], 0, mq, op));
	pv_tick_one(o);
	IF(!pv_hub.min, pv_hub_arm());
}

static void
pv_hub_del(id o)
{
	struct pv_sub **pp = &pv_hub.subs, *cur;
	UL i;
	while ((cur = *pp)) {
		if (cur->view_ptr == o) {
			*pp = cur->next;
			CFRelease((CFTypeRef)cur->wk);
			free(cur);
			break;
		}
		pp = &cur->next;
	}
	if (!pv_hub.subs) {
		pv_hub.cd = 0;
		IF(pv_hub.min,
		   (MV(pv_hub.min, "invalidate"), A(&pv_hub.min, 0)));
		REP(i, 4)
		IF(pv_hub.obs[i], (S1(i < 3 ? mak4_nc() : mak4_ws_nc(),
		                      "removeObserver:", pv_hub.obs[i]),
		                   A(&pv_hub.obs[i], 0)));
		cv_cache_clear();
	}
}
static void
play(id o, SEL c)
{
	struct pvd *s = PV(o);
	CR *ck = &s->ck;
	CGRect b = BN(o), bgr, cf, f;
	double w = b.size.width, h = b.size.height, sc, ms, tr, ox;
	PG g;
	const struct mak4_row_cache *row;
	struct mak4_row_layout sl;
	int rd;
	id ch[2], lbl, acc;
	UL nc = 0;
	MSUPER(void, o, NSV, c);
	RETV(w <= 0 || h < 20);
	row = pmeas(o, &g), sl = row->layout;
	if (s->fits && !sl.fits)
		fputs("Panel tasks no longer fit; controls are withheld until "
		      "enough width is available.\n",
		      stderr);
	s->fits = sl.fits, s->cf = s->chr && row->clock_fits;
	if (s->tsk)
		s->fits ? (f = RC(g.content.left + sl.tasks.x,
		                  h - g.frame.y - g.frame.h, sl.tasks.width,
		                  g.frame.h),
		           IF(!MID(s->tsk, "superview"), ADD(o, s->tsk)),
		           IF(!REQ(f, FR(s->tsk)), SFR(s->tsk, f))) :
			  REM(s->tsk);
	s->cend = g.content.right;
	ox = !sl.fits           ? 0 :
	     sl.menu.width > 0  ? sl.menu.x :
	     sl.tasks.width > 0 ? sl.tasks.x + sl.tasks.width + 4 :
	                          0;
	ms = g.content.left + ox;
	tr = w - g.content.right - (s->cf ? ck->content.width + 4 : 0);
	IF((s->ms != ms || s->tr != tr) &&
	           ((s->ms = ms), (s->tr = tr), s->tcb),
	   dispatch_async(MQ, s->tcb));
	bgr = RC(g.frame.x, h - g.frame.y - g.frame.h, g.frame.w, g.frame.h);
	rd = !REQ(bgr, s->bgr), s->bgr = bgr;
	if (s->chr && s->cv) {
		lbl = mak4_panel_clock_label(&s->clbl, ck->dateText,
		                             ck->timeText);
		S1(s->cel, "setAccessibilityValue:", lbl);
		f = mak4_clock_content_frame(ck, b, s->cend);
		MV1(s->cel, "setAccessibilityFrameInParentSpace:", CGRect, f);
		cf = RC(w - s->cend - ck->content.width, 0, ck->content.width,
		        h);
		IF(!REQ(FR(s->cv), cf), SFR(s->cv, cf));
		s->cf ? IF(!MID(s->cv, "superview"), ADD(o, s->cv)) :
			REM(s->cv);
	}
	sc = BCK(o, s->rsc), sc = sc == 1 || sc == 2 ? sc : 2;
	if (s->dbg && (!s->bg || !SEQ(s->bgsz, b.size) || s->bgsc != sc)) {
		char err[1024];
		CGImageRef im = mak4_panel_image(
			mak4_utf8(s->ast),
			mak4_eqs(G(s->cfg, "location"), "bottom") ? "bottom" :
								    "top",
			g.borders, g.frame.w, g.frame.h, sc, err, sizeof(err));
		if (!im) {
			id m = STR(err);
			IF(!MEQ(s->err, m),
			   fprintf(stderr, "Panel artwork: %s\n", err));
			A(&s->err, m), RIMG(s->bg), REM(s->tsk), REM(s->cv);
			s->fits = s->cf = 0, s->a_tsk = s->a_clk = -1, DSP(o);
			S1(o, "setAccessibilityChildren:",
			   MC("NSArray", "array"));
			return;
		}
		A(&s->err, 0), RIMG(s->bg), s->bg = im, s->bgsz = b.size;
		s->bgsc = sc, rd = 1;
	}
	{
		int wt = s->fits && s->tsk;
		int wc = s->cf && s->cel;

		if (s->a_tsk != wt || s->a_clk != wc) {
			IF(wt, ch[nc++] = s->tsk);
			IF(wc, ch[nc++] = s->cel);
			acc = MSG2(id, CLS("NSArray"),
			           "arrayWithObjects:count:", id *, ch, UL,
			           nc);
			S1(o, "setAccessibilityChildren:", acc);
			s->a_tsk = wt, s->a_clk = wc;
		}
	}
	IF(rd, DSP(o));
}
static void
pv_v(id o, SEL c)
{
	struct pvd *s = PV(o);
	UL i;
	id l, bg;
	double sc;
	if (Q("viewDidChangeBackingProperties"))
		MSUPER(void, o, NSV, c), LAY(o);
	else if (Q("updateLayer")) {
		RETV(!(l = LR(o)));
		sc = s->bgsc > 0 ? s->bgsc : 1, TXB;
		IF(MSG(CGColorRef, l, "backgroundColor"),
		   MV1(l, "setBackgroundColor:", CGColorRef, 0));
		if (!s->dbg || !s->bg || REQ(s->bgr, BN(o)))
			IF(s->bgl, (SB(s->bgl, "setHidden:", YES),
			            S1(s->bgl, "setContents:", 0))),
				setl(l, s->dbg ? s->bg : 0, sc);
		else {
			S1(l, "setContents:", 0);
			if (!s->bgl)
				bg = MC("CALayer", "layer"),
				S1(bg, "setActions:", NLA),
				MV2(l, "insertSublayer:atIndex:", id, bg,
				    unsigned, 0),
				A(&s->bgl, bg);
			SFR(s->bgl, s->bgr), setl(s->bgl, s->bg, sc);
			SB(s->bgl, "setHidden:", NO);
		}
		TXE;
	} else if (Q("start")) {
		WK w = s->wk;
		void (^sub)(id, UL) = ^(id it, UL g) {
		  id u = ((void)g, WL(w));
		  IF(u, (IF(PV(u)->tsk, S1(PV(u)->tsk, "setItems:", it)),
			 LAY(u), CF(u)));
		};
		RETV(s->on);
		s->on = 1;
		IF(s->mod,
		   A(&s->sub,
		     MSG1(id, s->mod, "subscribe:", void (^)(id, UL), sub)));
		if (s->chr) {
			pv_clock_ensure(o);
			pv_hub_add(o);
		}
	} else if (Q("stop")) {
		s->on = s->cd = 0, s->cgen++;
		IF(s->sub, (IF(s->mod, S1(s->mod, "unsubscribe:", s->sub)),
		            A(&s->sub, 0)));
		pv_hub_del(o);
	} else {
		id *ps[] = { &s->mod, &s->tsk, &s->ast,    &s->dp,
		             &s->dt,  &s->err, &s->cv,     &s->bgl,
		             &s->cfg, &s->cel, &s->mar_dir };
		pv_v(o, S("stop")), WR(s->wk), pv_clock_teardown(o);
		RIMG(s->bg);
		REP(i, 11) A(ps[i], 0);
		mak4_assign_block(&s->tcb, 0), MSUPER(void, o, NSV, c);
	}
}
FN(static Class, ipv, (void *st, uintptr_t a),
   static const struct md
           ms[] = { E(pinit, "@@:@@|initWithRoot:model:"),
                    E(pgid, "@@:|taskApplet surfaceConfiguration "
                            "accessibilityChildren"),
                    E(pgf, "d@:|menuStart trayRight"),
                    E(psf, "v@:d|setRenderingScale: setMenuEnd: "
                           "setStatusStart: setStatusWidth:"),
                    E(vbool, "B@:|contentFits drawsChrome drawsBackground "
                             "isOpaque wantsUpdateLayer"),
                    E(psb, "v@:B|setDrawsChrome: setDrawsBackground:"),
                    E(pso, "v@:@|setSurfaceConfiguration:"),
                    E(pso, "v@:@?|setTrayChanged:"),
                    E(ptf, "{CGRect={CGPoint=dd}{CGSize=dd}}@:|tasksFrame"),
                    E(vsz, "setFrameSize:"), E(pintr, "intrinsicContentSize"),
                    E(play, "layout"), E(ryes1, "acceptsFirstMouse:"),
                    E(pv_v, "v@:|dealloc viewDidChangeBackingProperties "
                            "updateLayer start stop") };
   return (void)st, (void)a,
          pvc ? pvc :
                (pvc = dcls("MAK4PanelPreview", sizeof(struct pvd), ms, 14,
                            &pvo));)
FN(Class, mak4_panel_preview_class, (void), return ipv(0, 0);)
MAK4_CLASS_STUB(mak4_panel_preview_stub, "MAK4PanelPreview", ipv);
__attribute__((constructor))
FN(static void, reg_pv, (void),
   IF(objc_getClass("NSView"), (mak4_panel_clock_view_class(), ipv(0, 0)));)
	FN(static void, sloop, (void *ctx),
	   SEL s = S("otherEventWithType:location:modifierFlags:timestamp:"
	             "windowNumber:context:subtype:data1:data2:");
	   id ev = ((id (*)(id, SEL, UL, CGPoint, UL, double, long, id, short,
	                    long, long))objc_msgSend)(CLS("NSEvent"), s, 15,
	                                              CGPointZero, 0, 0, 0, 0,
	                                              0, 0, 0);
	   (void)ctx; S1(NSApp, "stop:", 0);
	   MV2(NSApp, "postEvent:atStart:", id, ev, BOOL, NO);)
		FN(void, runUntilStopped, (double dur),
		   static const int sigs[3] = { SIGINT, SIGTERM, SIGHUP };
		   void (*old[3])(int); dispatch_source_t srcs[3]; id exp = 0;
		   int i; REP(i, 3) old[i] = signal(sigs[i], SIG_IGN),
		          srcs[i] = dispatch_source_create(
				  DISPATCH_SOURCE_TYPE_SIGNAL,
				  (uintptr_t)sigs[i], 0, MQ),
		          dispatch_source_set_event_handler_f(srcs[i], sloop),
		          dispatch_resume(srcs[i]);
		   IF(dur > 0, exp = tmr(dur,
		                         ^(id t) {
					   (void)t, sloop(0);
					 }));
		   MV(NSApp, "run"); IF(exp, MV(exp, "invalidate"));
		   REP(i, 3) dispatch_source_cancel(srcs[i]),
		   dispatch_release(srcs[i]),
		   signal(sigs[i], old[i]);) int runPanelPreview(id root,
		                                                 int h,
		                                                 double dur)
{
	static const char *wb[4] = { "setReleasedWhenClosed:",
	                             "setHidesOnDeactivate:", "setOpaque:",
	                             "setHasShadow:" };
	id scr, mod, vw, win, disp, obs, cfg;
	CGRect v;
	void (^scb)(id);
	int i, bot;
	IF(h < 20 || h > 256, RAISE("Preview height must be 20..256 points"));
	MC("NSApplication", "sharedApplication");
	MSG1(BOOL, NSApp, "setActivationPolicy:", long, 2);
	IF(!(scr = MC("NSScreen", "mainScreen")),
	   RAISE("No display available"));
	v = MRECT(scr, "visibleFrame"),
	cfg = mak4_surface_configuration(root, 0);
	bot = mak4_kind(cfg, "NSDictionary") &&
	      mak4_surface_config(cfg).location == MAK4_PANEL_LOCATION_BOTTOM;
	mod = MID((id)mak4_dock_items_class(), "new");
	vw = MSG2(id, MID((id)ipv(0, 0), "alloc"), "initWithRoot:model:", id,
	          root, id, mod);
	IF(mak4_kind(cfg, "NSDictionary"),
	   S1(vw, "setSurfaceConfiguration:", cfg));
	win = MSG4(id, MID(CLS("NSPanel"), "alloc"),
	           "initWithContentRect:styleMask:backing:defer:", CGRect,
	           WRC(v, bot), UL, 1UL << 7, UL, 2, BOOL, NO);
	REP(i, 4) SB(win, wb[i], NO);
	S1(win, "setBackgroundColor:", MC("NSColor", "clearColor"));
	MV1(win, "setLevel:", long, 3),
		MV1(win, "setCollectionBehavior:", UL, 0x152);
	S1(win, "setContentView:", vw), MV(vw, "start"),
		MV(vw, "layoutSubtreeIfNeeded");
	if (!MB(vw, "contentFits"))
		return MV(vw, "stop"), MV(win, "close"), CF(win), CF(vw),
		       mak4_rel(mod),
		       fputs("Panel tasks do not fit this display at the "
		             "requested "
		             "height. Try a smaller height.\n",
		             stderr),
		       1;
	disp = G(MID(scr, "deviceDescription"), "NSScreenNumber");
	scb = ^(id note) {
	  id scrs = mak4_screens(), tgt = 0, c;
	  UL j, n = mak4_count(scrs);
	  CGRect a;
	  for ((void)note, j = 0; j < n && !tgt; j++)
		  IF(MEQ(G(MID((c = mak4_at(scrs, j)), "deviceDescription"),
			   "NSScreenNumber"),
			 disp),
		     tgt = c);
	  RETV(!tgt && !(tgt = MC("NSScreen", "mainScreen")));
	  a = MRECT(tgt, "visibleFrame");
	  MV2(win, "setFrame:display:", CGRect, WRC(a, bot), BOOL, YES),
		  LAY(vw);
	};
	obs = mak4_addobs(mak4_nc(),
	                  NSApplicationDidChangeScreenParametersNotification,
	                  0, MC("NSOperationQueue", "mainQueue"), scb);
	MV(win, "orderFrontRegardless");
	fputs("KDE task/clock preview is running below the native menu bar.\n"
	      "Click an app to open/reopen; Command-click a file target to "
	      "reveal it in Finder.\n"
	      "Stop with Ctrl-C in this terminal. Native Dock/menu/status "
	      "services remain active.\n",
	      stderr);
	runUntilStopped(dur), S1(mak4_nc(), "removeObserver:", obs);
	MV(vw, "stop"), S1(win, "orderOut:", 0), MV(win, "close");
	return CF(win), CF(vw), mak4_rel(mod), mak4_panel_cache_clear(), 0;
}
