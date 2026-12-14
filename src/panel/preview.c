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
#include "../lru.h"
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
typedef unsigned long UL;
struct cvd {
	CR *r;
	double rsc, csc, cch, cbot;
	UL gen, cgen;
	CGImageRef img;
	id ct, cd;
	CGSize csz;
};
struct pvd {
	mak4_wbox wk;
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
	int gv, chr, dbg, fits, cf, on, ck_in, mar_bot, a_tsk, a_clk;
};
static Class cvc, pvc;
static ptrdiff_t cvo, pvo;
#define CV(o) ((struct cvd *)((char *)(o) + cvo))
#define PV(o) ((struct pvd *)((char *)(o) + pvo))
#define IF(c, a) ((c) ? (void)(a) : (void)0)
#define RETV(c) \
        if (c)  \
        return
#define RET(c, v) \
        if (c)    \
        return (v)
#define REP(i, n) for ((i) = 0; (i) < (n); (i)++)
#define E(f, s) { (IMP)(f), s }

static void
setl(id l, CGImageRef i, double s)
{
	MV1(l, "setContents:", id, (id)i);
	IF(i, (MV1(l, "setContentsScale:", CGFloat, s),
	       MV1(l, "setContentsGravity:", id, kCAGravityResize)));
}

static id
tmr(double d, void (^b)(id))
{
	id r = MC("NSRunLoop", "mainRunLoop"),
	   t = MSG3(id, CLS("NSTimer"),
	            "timerWithTimeInterval:repeats:block:", double, d, BOOL,
	            NO, void (^)(id), b);
	IF(d >= 1.0, MV1(t, "setTolerance:", double, 0.25));
	MV2(r, "addTimer:forMode:", id, t, id, NSRunLoopCommonModes);
	return t;
}

static BOOL
vbool(id o, SEL c)
{
	struct pvd *s;
	RET(sel_isEqual(c, sel_registerName("wantsUpdateLayer")), YES);
	RET(sel_isEqual(c, sel_registerName("isOpaque")) ||
	            sel_isEqual(c, sel_registerName("isAccessibilityElement")),
	    NO);
	s = PV(o);
	return (sel_isEqual(c, sel_registerName("contentFits")) ? s->fits :
	        sel_isEqual(c, sel_registerName("drawsChrome")) ? s->chr :
	                                                          s->dbg) != 0;
}

static BOOL
ryes1(id s, SEL c, id e)
{
	(void)s;
	(void)c;
	(void)e;
	return YES;
}

static id
rnil1(id s, SEL c, CGPoint p)
{
	(void)s;
	(void)c;
	(void)p;
	return (id)0;
}

static id
cinit(id o, SEL c, CGRect f)
{
	IF((o = MSUPER1(id, o, CLS("NSView"), c, CGRect, f)),
	   (MV1(o, "setWantsLayer:", BOOL, YES),
	    MV1(o, "setLayerContentsRedrawPolicy:", long, 1)));
	return o;
}

static void
vsz(id o, SEL c, CGSize z)
{
	MSUPER1(void, o, CLS("NSView"), c, CGSize, z);
	object_getClass(o) == cvc ? MV1(o, "setNeedsDisplay:", BOOL, YES) :
				    MV1(o, "setNeedsLayout:", BOOL, YES);
}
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
cv_entry_free(struct cv_cache_entry *e)
{
	IF(e->ct, CFRelease(e->ct));
	IF(e->cd, CFRelease(e->cd));
	IF(e->font, CFRelease(e->font));
	IF(e->fg, CGColorRelease(e->fg));
	IF(e->img, CGImageRelease(e->img));
}
static void
cv_cache_clear(void)
{
	size_t i;
	REP(i, cv_cache_n) cv_entry_free(&cv_cache[i]);
	memset(cv_cache, 0, sizeof(cv_cache));
	cv_cache_n = 0;
}
static CGImageRef
cv_cache_get(const CR *r, CGSize sz, double sc, id ts, id ds)
{
	struct cv_cache_entry tmp;
	size_t i;
	for (i = cv_cache_n; i-- > 0;) {
		struct cv_cache_entry *e = &cv_cache[i];
		if (CGSizeEqualToSize(e->sz, sz) && e->sc == sc &&
		    e->cch == r->contentHeight &&
		    e->cbot == r->contentBottom && mak4_eq(e->ct, ts) &&
		    mak4_eq(e->cd, ds) &&
		    (e->font == r->font ||
		     (e->font && r->font && CFEqual(e->font, r->font))) &&
		    (e->fg == r->foreground ||
		     (e->fg && r->foreground &&
		      CGColorEqualToColor(e->fg, r->foreground)))) {
			CGImageRef img = CGImageRetain(e->img);
			mak4_lru_promote(cv_cache, sizeof(tmp), cv_cache_n, i,
			                 &tmp);
			return img;
		}
	}
	return 0;
}
static void
cv_cache_put(const CR *r, CGSize sz, double sc, id ts, id ds, CGImageRef img)
{
	struct cv_cache_entry e;
	RETV(!img);
	if (cv_cache_n == 2) {
		cv_entry_free(&cv_cache[0]);
		mak4_lru_shift(cv_cache, sizeof(e), 2);
		cv_cache_n--;
	}
	cv_cache[cv_cache_n++] = (struct cv_cache_entry){
		sz,
		sc,
		r->contentHeight,
		r->contentBottom,
		ts ? (id)CFStringCreateCopy(0, (CFStringRef)ts) : 0,
		ds ? (id)CFStringCreateCopy(0, (CFStringRef)ds) : 0,
		r->font ? (void *)CFRetain(r->font) : 0,
		r->foreground ? CGColorRetain(r->foreground) : 0,
		CGImageRetain(img)
	};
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
	if (sel_isEqual(c, sel_registerName("dealloc"))) {
		IF(s->img, (CGImageRelease(s->img), s->img = 0));
		mak4_assign(&s->ct, 0);
		mak4_assign(&s->cd, 0);
		return MSUPER(void, o, CLS("NSView"), c);
	}
	if (sel_isEqual(c,
	                sel_registerName("viewDidChangeBackingProperties"))) {
		MSUPER(void, o, CLS("NSView"), c);
		MV1(o, "setNeedsDisplay:", BOOL, YES);
		return;
	}
	RETV(!(l = MID(o, "layer")));
	b = mak4_bounds(o);
	if (!s->r || !s->r->enabled || mak4_empty_rect(b)) {
		IF(s->img, (CGImageRelease(s->img), s->img = 0));
		mak4_assign(&s->ct, 0);
		mak4_assign(&s->cd, 0);
		mak4_tx_begin();
		MV1(l, "setContents:", id, 0);
		mak4_tx_commit();
		return;
	}
	sc = mak4_backing_scale(o, s->rsc);
	ts = s->r->timeText ? (id)s->r->timeText : STR("");
	ds = s->r->dateText ? (id)s->r->dateText : STR("");
	if (!(s->img && CGSizeEqualToSize(s->csz, b.size) && s->csc == sc &&
	      s->cgen == s->gen && s->cch == s->r->contentHeight &&
	      s->cbot == s->r->contentBottom && mak4_eq(s->ct, ts) &&
	      mak4_eq(s->cd, ds))) {
		IF(s->img, (CGImageRelease(s->img), s->img = 0));
		if (!(s->img = cv_cache_get(s->r, b.size, sc, ts, ds))) {
			pw = (size_t)ceil(b.size.width * sc);
			ph = (size_t)ceil(b.size.height * sc);
			if (pw && ph && (ctx = mak4_frame_context(pw, ph))) {
				CGContextScaleCTM(ctx, sc, sc);
				mak4_clock_draw(s->r, ctx, b, b, 0);
				s->img = CGBitmapContextCreateImage(ctx);
				CGContextRelease(ctx);
				cv_cache_put(s->r, b.size, sc, ts, ds, s->img);
			}
		}
		mak4_assign_copy(&s->ct, ts);
		mak4_assign_copy(&s->cd, ds);
		s->csz = b.size;
		s->csc = sc;
		s->cgen = s->gen;
		s->cch = s->r->contentHeight;
		s->cbot = s->r->contentBottom;
	}
	mak4_tx_begin();
	MV1(l, "setActions:", id, mak4_no_layer_actions());
	setl(l, s->img, sc);
	mak4_tx_commit();
}

Class
mak4_panel_clock_view_class(void)
{
	static const struct mak4_method_spec ms[] = {
		E(cinit, "initWithFrame:"), E(rnil1, "hitTest:"),
		E(vbool,
		  "B@:|isAccessibilityElement isOpaque wantsUpdateLayer"),
		E(vsz, "setFrameSize:"),
		E(cv_v, "v@:|dealloc viewDidChangeBackingProperties "
		        "updateLayer")
	};
	IF(!cvc, cvc = mak4_define_class_spec(
			 "NSView", "MAK4PanelClockView", sizeof(struct cvd),
			 ms, sizeof(ms) / sizeof(*ms), (&cvo)));
	return cvc;
}

static void
pmar(const char *d, const char *loc, struct mak4_panel_insets *o)
{
	char err[1024] = { 0 };
	double f[4];
	IF(!mak4_panel_margins_err(d, loc, f, err, sizeof(err)),
	   mak4_raise(NSInvalidArgumentException,
	              err[0] ? err : "Panel margins error"));
	o->left = (int)lround(f[0]);
	o->top = (int)lround(f[1]);
	o->right = (int)lround(f[2]);
	o->bottom = (int)lround(f[3]);
}

static id
asub(id r, const char *ro, const char *fb)
{
	char d[PATH_MAX];
	return mak4_asset_dir(mak4_fsrep(r), ro, d, sizeof(d)) ?
	               STR(d) :
	               mak4_path_join(r, fb);
}
static void pv_hub_add(id o);
static void pv_hub_del(id o);

static void
pv_clock_apply_style(struct pvd *s)
{
	id fv = s->cfg ? mak4_get(s->cfg, "fontSize") : 0;
	id fg = s->cfg ? mak4_surface_color(mak4_get(s->cfg, "text"),
	                                    MC("NSColor", "whiteColor")) :
	                 MC("NSColor", "whiteColor");
	mak4_clock_set_font(
		&s->ck,
		(CTFontRef)MSG1(id, CLS("NSFont"),
		                "menuBarFontOfSize:", CGFloat,
		                fmin(fmax(fv ? mak4_double(fv) : 14, 8), 32)));
	mak4_clock_set_foreground(&s->ck, MSG(CGColorRef, fg, "CGColor"));
}
static void
pv_clock_ensure(id o)
{
	struct pvd *s = PV(o);
	id el, cv;
	RETV(!s->chr || s->cv);
	IF(!s->ck_in, (mak4_clock_init(&s->ck), s->ck_in = 1));
	s->ck.enabled = 1;
	pv_clock_apply_style(s);
	el = MC("NSAccessibilityElement", "new");
	mak4_assign(&s->cel, el);
	CFRelease(el);
	MV1(el, "setAccessibilityRole:", id, NSAccessibilityStaticTextRole);
	MV1(el, "setAccessibilityLabel:", id, STR("Clock"));
	MV1(el, "setAccessibilityParent:", id, o);
	cv = MID((id)mak4_panel_clock_view_class(), "new");
	mak4_assign(&s->cv, cv);
	CFRelease(cv);
	CV(cv)->r = &s->ck;
	CV(cv)->rsc = s->rsc;
	MV1(o, "addSubview:", id, cv);
	mak4_clock_build(&s->ck, NAN);
	CV(cv)->gen++;
	MV1(cv, "setNeedsDisplay:", BOOL, YES);
	s->a_clk = -1;
}
static void
pv_clock_teardown(id o)
{
	struct pvd *s = PV(o);
	pv_hub_del(o);
	IF(s->cv,
	   (CV(s->cv)->r = 0, IF(s->cv, MV(s->cv, "removeFromSuperview")),
	    mak4_assign(&s->cv, 0)));
	mak4_assign(&s->cel, 0);
	IF(s->ck_in, (mak4_clock_destroy(&s->ck), s->ck_in = 0));
	mak4_panel_clock_label_clear(&s->clbl);
	s->cf = 0;
	s->a_clk = -1;
}
static void
pv_set_chrome(id o, int want)
{
	struct pvd *s = PV(o);
	s->chr = want;
	if (!want)
		pv_clock_teardown(o);
	else if (s->on) {
		pv_clock_ensure(o);
		pv_hub_add(o);
	}
}

static id
pinit(id o, SEL c, id root, id mod)
{
	struct pvd *s;
	id t;
	void (^af)(id) = ^(id err) {
	  const char *ld =
		  err ? mak4_cstr(MID(err, "localizedDescription")) : 0;
	  fprintf(stderr, "Panel action: %s\n", ld ? ld : "unknown");
	};
	RET(((void)c, !(o = cinit(o, sel_registerName("initWithFrame:"),
	                          CGRectMake(0, 0, 800, 24)))),
	    0);
	s = PV(o);
	s->wk = mak4_wbox_new(o);
	mak4_assign(&s->mod, mod);
	mak4_assign(&s->dp, asub(root, "panel", "build/assets/panel"));
	mak4_assign(&s->ast, s->dp);
	mak4_assign(&s->dt, asub(root, "tasks", "build/assets/tasks"));
	pmar(mak4_utf8(s->ast), "top", &s->mar);
	mak4_assign(&s->mar_dir, s->ast);
	s->mar_bot = 0;
	if (mod) {
		id fdir = mak4_path_join(
			asub(root, "icons", "build/assets/icons"),
			"places/start-here-kde");
		t = MSG2(id, MID((id)mak4_task_applet_class(), "alloc"),
		         "initWithAssets:model:", id, s->dt, id, mod);
		mak4_assign(&s->tsk, t);
		mak4_rel(t);
		MV1(t, "setFinderIconDirectory:", id, fdir);
		MV1(t, "setColorsFile:", id,
		    mak4_path_join(asub(root, "tray", "build/assets/tray"),
		                   "colors"));
		MV1(t, "setActivationFailed:", void (^)(id), af);
		MV1(o, "addSubview:", id, t);
		MV1(t, "setItems:", id, MID(mod, "items"));
	}
	s->chr = s->dbg = 1;
	s->a_tsk = s->a_clk = -1;
	MV1(o, "setAccessibilityRole:", id, NSAccessibilityGroupRole);
	MV1(o, "setAccessibilityLabel:", id, STR("Panel preview"));
	return o;
}

static id
pgid(id o, SEL c)
{
	struct mak4_space_target t = { 0 };
	id w;
	RET(sel_isEqual(c, sel_registerName("taskApplet")), PV(o)->tsk);
	RET(sel_isEqual(c, sel_registerName("surfaceConfiguration")),
	    PV(o)->cfg);
	w = MID(o, "window");
	mak4_space_binding(w, &t);
	RET(t.space && (!w || !MB(w, "isOnActiveSpace")),
	    MC("NSArray", "array"));
	return MSUPER(id, o, CLS("NSView"), c);
}

static CGFloat
pgf(id o, SEL c)
{
	return sel_isEqual(c, sel_registerName("menuStart")) ? PV(o)->ms :
	                                                       PV(o)->tr;
}

static CGRect
ptf(id o, SEL c)
{
	id t = PV(o)->tsk;
	return (void)c, t && MID(t, "superview") ? mak4_frame(t) : CGRectZero;
}

static void
psf(id o, SEL c, CGFloat v)
{
	struct pvd *s = PV(o);
	double *sl;
	if (sel_isEqual(c, sel_registerName("setRenderingScale:"))) {
		IF(v != 0 && v != 1 && v != 2,
		   mak4_raise(NSInvalidArgumentException,
		              "Invalid rendering scale"));
		IF(s->rsc != v,
		   (s->rsc = v,
		    IF(s->cv, (CV(s->cv)->rsc = v,
		               MV1(s->cv, "setNeedsDisplay:", BOOL, YES))),
		    MV1(o, "setNeedsLayout:", BOOL, YES),
		    IF(s->tsk,
		       MV1(s->tsk, "setRenderingScale:", CGFloat, v))));
		return;
	}
	sl = sel_isEqual(c, sel_registerName("setMenuEnd:"))     ? &s->mend :
	     sel_isEqual(c, sel_registerName("setStatusStart:")) ? &s->ss :
	                                                           &s->sw;
	IF(*sl != v, (*sl = v, MV1(o, "setNeedsLayout:", BOOL, YES)));
}
static void
psb(id o, SEL c, BOOL v)
{
	struct pvd *s = PV(o);
	int ic = sel_isEqual(c, sel_registerName("setDrawsChrome:")),
	    b = v != 0;
	IF(ic, pv_set_chrome(o, b));
	IF(s->dbg != b,
	   (s->dbg = b, IF(s->bg, (CGImageRelease(s->bg), s->bg = 0)),
	    MV1(o, "setNeedsLayout:", BOOL, YES),
	    MV1(o, "setNeedsDisplay:", BOOL, YES)));
	IF(ic, (MV(o, "invalidateIntrinsicContentSize"),
	        MV1(o, "setNeedsLayout:", BOOL, YES),
	        MV1(o, "setNeedsDisplay:", BOOL, YES)));
}
static void
pso(id o, SEL c, id val)
{
	struct pvd *s = PV(o);
	id p, ta;
	int bot;
	if (sel_isEqual(c, sel_registerName("setTrayChanged:"))) {
		mak4_assign_block(&s->tcb, val);
		return;
	}
	RETV(mak4_eq(s->cfg, val));
	bot = mak4_eqs(mak4_get(val, "location"), "bottom");
	p = mak4_get(val, "panelAssets"), p = p ? p : s->dp;
	if (!mak4_eq(s->mar_dir, p) || s->mar_bot != bot) {
		pmar(mak4_utf8(p), bot ? "bottom" : "top", &s->mar);
		mak4_assign(&s->mar_dir, p);
		s->mar_bot = bot;
	}
	ta = mak4_get(val, "taskAssets");
	IF(s->tsk, (MV1(s->tsk, "setAssetsDirectory:", id, ta ? ta : s->dt),
	            MV1(s->tsk, "setTopEdge:", BOOL, !bot)));
	mak4_assign(&s->ast, p);
	mak4_assign_copy(&s->cfg, val);
	if (s->cv) {
		pv_clock_apply_style(s);
		mak4_clock_formats_clear(&s->ck.formats);
		mak4_clock_build(&s->ck, NAN);
		CV(s->cv)->gen++;
		MV1(s->cv, "setNeedsDisplay:", BOOL, YES);
	}
	s->gv = 0;
	IF(s->bg, (CGImageRelease(s->bg), s->bg = 0));
	MV(o, "invalidateIntrinsicContentSize");
	MV1(o, "setNeedsLayout:", BOOL, YES);
	MV1(o, "setNeedsDisplay:", BOOL, YES);
}
static const struct mak4_row_cache *
pmeas(id o, PG *go)
{
	struct pvd *s = PV(o);
	PG *g = &s->g;
	CR *ck = &s->ck;
	CGRect b = mak4_bounds(o);
	double w = b.size.width, h = b.size.height, ch, l, r, mw;
	struct mak4_row_widths rw = { 0 };
	CGSize sz;
	if (!s->gv || s->gw != w || s->gh != h) {
		struct mak4_panel_config c = mak4_surface_config(
			s->cfg ? s->cfg : MC("NSDictionary", "dictionary"));
		struct mak4_panel_rect d = { 0, 0, (int)lround(w),
		                             (int)fmax(900, (int)h * 2) };
		int gap = (int)round(MAK4_PANEL_FLOATING_GAP * c.floatingness);
		c.thickness = (int)lround(h) - (c.floating ? 2 * gap : 0);
		*g = mak4_panel_layout(c, d, 0, s->mar, 0);
		s->gw = w;
		s->gh = h;
		s->gv = 1;
	}
	if (s->chr) {
		pv_clock_ensure(o);
		ch = h - g->content.top - g->content.bottom;
		if (s->cv && (ck->contentHeight != ch ||
		              ck->contentBottom != g->content.bottom)) {
			ck->contentBottom = g->content.bottom;
			IF(ck->contentHeight != ch,
			   (ck->contentHeight = ch,
			    mak4_clock_build(ck, NAN)));
			MV1(s->cv, "setNeedsDisplay:", BOOL, YES);
		}
	}
	if (s->tsk) {
		sz = mak4_frame(s->tsk).size;
		MV1(s->tsk, "setLauncherInset:", CGFloat,
		    g->content.top - g->frame.y);
		IF(sz.height != g->frame.h,
		   MV1(s->tsk, "setFrameSize:", CGSize,
		       CGSizeMake(sz.width, g->frame.h)));
	}
	*go = *g;
	l = g->content.left;
	r = w - g->content.right;
	rw.tasks =
		s->tsk ? MSG(CGSize, s->tsk, "intrinsicContentSize").width : 0;
	rw.clock = s->chr && s->cv ? ck->content.width : 0;
	rw.menu = s->mend > l ? s->mend - l : 0;
	rw.status = s->sw > 0 ? s->sw : s->ss > 0 && s->ss < r ? r - s->ss : 0;
	mw = s->tsk ? MD(s->tsk, "minimumContentWidth") : 0;
	return mak4_row_get(&s->row, w - l - g->content.right, rw, mw);
}

static CGSize
pintr(id o, SEL c)
{
	PG g;
	const struct mak4_row_cache *r = pmeas(o, &g);
	(void)c;
	return CGSizeMake(ceil(r->required) + g.content.left + g.content.right,
	                  mak4_bounds(o).size.height);
}
struct pv_sub {
	struct pv_sub *next;
	id view_ptr;
	mak4_wbox wk;
};
static struct {
	struct pv_sub *subs;
	id min, obs[4];
	int cd;
} pv_hub;
static void pv_hub_tick(int rst);
static void
pv_tick_one(id o)
{
	struct pvd *s = PV(o);
	RETV(!s->chr || !s->cv);
	mak4_clock_build(&s->ck, NAN);
	MV1(s->cv, "setNeedsDisplay:", BOOL, YES);
	MV(o, "invalidateIntrinsicContentSize");
	MV1(o, "setNeedsLayout:", BOOL, YES);
}
static void
pv_hub_arm(void)
{
	double dl;
	IF(pv_hub.min,
	   (MV(pv_hub.min, "invalidate"), mak4_assign(&pv_hub.min, 0)));
	RETV(!pv_hub.subs);
	dl = fmax(0.05,
	          60 - fmod(MD(MC("NSDate", "date"), "timeIntervalSince1970"),
	                    60));
	mak4_assign(&pv_hub.min, tmr(dl, ^(id t) {
	  (void)t, pv_hub_tick(0);
	}));
}
static void
pv_hub_tick(int rst)
{
	struct pv_sub *it;
	id u;
	for (it = pv_hub.subs; it; it = it->next) {
		if (!(u = mak4_wbox_load(it->wk)))
			continue;
		if (PV(u)->on && PV(u)->chr && PV(u)->cv) {
			IF(rst, mak4_clock_formats_clear(&PV(u)->ck.formats));
			pv_tick_one(u);
		}
		CFRelease(u);
	}
	pv_hub_arm();
}
static void
pv_hub_add(id o)
{
	struct pv_sub *sub, *it;
	id ns[4] = { NSCurrentLocaleDidChangeNotification,
	             NSSystemTimeZoneDidChangeNotification,
	             NSSystemClockDidChangeNotification,
	             NSWorkspaceDidWakeNotification };
	UL i;
	for (it = pv_hub.subs; it; it = it->next)
		RETV(it->view_ptr == o);
	if (!(sub = calloc(1, sizeof(*sub))))
		return;
	sub->view_ptr = o;
	sub->wk = (mak4_wbox)CFRetain((CFTypeRef)PV(o)->wk);
	sub->next = pv_hub.subs;
	pv_hub.subs = sub;
	if (!pv_hub.obs[0]) {
		id mq = MC("NSOperationQueue", "mainQueue");
		void (^op)(id) = ^(id note) {
		  (void)note;
		  if (!pv_hub.cd && pv_hub.subs && (pv_hub.cd = 1))
			  dispatch_async(dispatch_get_main_queue(), ^{
			    pv_hub.cd = 0;
			    IF(pv_hub.subs,
			       (cv_cache_clear(), pv_hub_tick(1)));
			  });
		};
		REP(i, 4)
		mak4_assign(&pv_hub.obs[i],
		            mak4_addobs(i < 3 ? mak4_nc() : mak4_ws_nc(),
		                        ns[i], 0, mq, op));
	}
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
	RETV(pv_hub.subs);
	pv_hub.cd = 0;
	IF(pv_hub.min,
	   (MV(pv_hub.min, "invalidate"), mak4_assign(&pv_hub.min, 0)));
	REP(i, 4)
	IF(pv_hub.obs[i], (MV1(i < 3 ? mak4_nc() : mak4_ws_nc(),
	                       "removeObserver:", id, pv_hub.obs[i]),
	                   mak4_assign(&pv_hub.obs[i], 0)));
	cv_cache_clear();
}
static void
play(id o, SEL c)
{
	struct pvd *s = PV(o);
	CR *ck = &s->ck;
	CGRect b = mak4_bounds(o), bgr, f;
	double w = b.size.width, h = b.size.height, sc, ms, tr, ox;
	PG g;
	const struct mak4_row_cache *row;
	struct mak4_row_layout sl;
	int rd, wt, wc;
	id ch[2];
	UL nc = 0;
	MSUPER(void, o, CLS("NSView"), c);
	RETV(w <= 0 || h < 20);
	row = pmeas(o, &g);
	sl = row->layout;
	IF(s->fits && !sl.fits,
	   fputs("Panel tasks no longer fit; controls are withheld until "
	         "enough width is available.\n",
	         stderr));
	s->fits = sl.fits;
	s->cf = s->chr && row->clock_fits;
	if (s->tsk)
		s->fits ? (f = CGRectMake(g.content.left + sl.tasks.x,
		                          h - g.frame.y - g.frame.h,
		                          sl.tasks.width, g.frame.h),
		           IF(!MID(s->tsk, "superview"),
		              MV1(o, "addSubview:", id, s->tsk)),
		           mak4_set_frame_if(s->tsk, f)) :
			  IF(s->tsk, MV(s->tsk, "removeFromSuperview"));
	s->cend = g.content.right;
	ox = !sl.fits           ? 0 :
	     sl.menu.width > 0  ? sl.menu.x :
	     sl.tasks.width > 0 ? sl.tasks.x + sl.tasks.width + 4 :
	                          0;
	ms = g.content.left + ox;
	tr = w - g.content.right - (s->cf ? ck->content.width + 4 : 0);
	IF((s->ms != ms || s->tr != tr) &&
	           ((s->ms = ms), (s->tr = tr), s->tcb),
	   dispatch_async(dispatch_get_main_queue(), s->tcb));
	bgr = CGRectMake(g.frame.x, h - g.frame.y - g.frame.h, g.frame.w,
	                 g.frame.h);
	rd = !CGRectEqualToRect(bgr, s->bgr);
	s->bgr = bgr;
	if (s->chr && s->cv) {
		MV1(s->cel, "setAccessibilityValue:", id,
		    mak4_panel_clock_label(&s->clbl, ck->dateText,
		                           ck->timeText));
		MV1(s->cel, "setAccessibilityFrameInParentSpace:", CGRect,
		    mak4_clock_content_frame(ck, b, s->cend));
		mak4_set_frame_if(s->cv,
		                  CGRectMake(w - s->cend - ck->content.width,
		                             0, ck->content.width, h));
		s->cf ? IF(!MID(s->cv, "superview"),
		           MV1(o, "addSubview:", id, s->cv)) :
			IF(s->cv, MV(s->cv, "removeFromSuperview"));
	}
	sc = mak4_backing_scale(o, s->rsc), sc = sc == 1 || sc == 2 ? sc : 2;
	if (s->dbg &&
	    (!s->bg || !CGSizeEqualToSize(s->bgsz, b.size) || s->bgsc != sc)) {
		char err[1024];
		CGImageRef im = mak4_panel_image(
			mak4_utf8(s->ast), s->mar_bot ? "bottom" : "top",
			g.borders, g.frame.w, g.frame.h, sc, err, sizeof(err));
		if (!im) {
			id m = STR(err);
			IF(!mak4_eq(s->err, m),
			   fprintf(stderr, "Panel artwork: %s\n", err));
			mak4_assign(&s->err, m);
			IF(s->bg, (CGImageRelease(s->bg), s->bg = 0));
			IF(s->tsk, MV(s->tsk, "removeFromSuperview"));
			IF(s->cv, MV(s->cv, "removeFromSuperview"));
			s->fits = s->cf = 0;
			s->a_tsk = s->a_clk = -1;
			rd = 1;
		} else {
			mak4_assign(&s->err, 0);
			IF(s->bg, (CGImageRelease(s->bg), s->bg = 0));
			s->bg = im;
			s->bgsz = b.size;
			s->bgsc = sc;
			rd = 1;
		}
	}
	wt = s->fits && s->tsk;
	wc = s->cf && s->cel;
	if (s->a_tsk != wt || s->a_clk != wc) {
		IF(wt, ch[nc++] = s->tsk);
		IF(wc, ch[nc++] = s->cel);
		MV1(o, "setAccessibilityChildren:", id,
		    MSG2(id, CLS("NSArray"), "arrayWithObjects:count:", id *,
		         ch, UL, nc));
		s->a_tsk = wt;
		s->a_clk = wc;
	}
	IF(rd, MV1(o, "setNeedsDisplay:", BOOL, YES));
}
static void
pv_v(id o, SEL c)
{
	struct pvd *s = PV(o);
	UL i;
	id l, bg;
	double sc;
	if (sel_isEqual(c,
	                sel_registerName("viewDidChangeBackingProperties"))) {
		MSUPER(void, o, CLS("NSView"), c);
		MV1(o, "setNeedsLayout:", BOOL, YES);
	} else if (sel_isEqual(c, sel_registerName("updateLayer"))) {
		RETV(!(l = MID(o, "layer")));
		sc = s->bgsc > 0 ? s->bgsc : 1, mak4_tx_begin();
		IF(MSG(CGColorRef, l, "backgroundColor"),
		   MV1(l, "setBackgroundColor:", CGColorRef, 0));
		if (!s->dbg || !s->bg ||
		    CGRectEqualToRect(s->bgr, mak4_bounds(o))) {
			IF(s->bgl, (MV1(s->bgl, "setHidden:", BOOL, YES),
			            MV1(s->bgl, "setContents:", id, 0)));
			setl(l, s->dbg ? s->bg : 0, sc);
		} else {
			MV1(l, "setContents:", id, 0);
			if (!s->bgl) {
				bg = MC("CALayer", "layer");
				MV1(bg, "setActions:", id,
				    mak4_no_layer_actions());
				MV2(l, "insertSublayer:atIndex:", id, bg,
				    unsigned, 0);
				mak4_assign(&s->bgl, bg);
			}
			mak4_setframe(s->bgl, s->bgr);
			setl(s->bgl, s->bg, sc);
			MV1(s->bgl, "setHidden:", BOOL, NO);
		}
		mak4_tx_commit();
	} else if (sel_isEqual(c, sel_registerName("start"))) {
		mak4_wbox w = s->wk;
		void (^sub)(id, UL) = ^(id it, UL g) {
		  id u = ((void)g, mak4_wbox_load(w));
		  IF(u, (IF(PV(u)->tsk, MV1(PV(u)->tsk, "setItems:", id, it)),
			 MV1(u, "setNeedsLayout:", BOOL, YES), CFRelease(u)));
		};
		RETV(s->on);
		s->on = 1;
		IF(s->mod, mak4_assign(&s->sub, MSG1(id, s->mod, "subscribe:",
		                                     void (^)(id, UL), sub)));
		IF(s->chr, (pv_clock_ensure(o), pv_hub_add(o)));
	} else if (sel_isEqual(c, sel_registerName("stop"))) {
		s->on = 0;
		IF(s->sub,
		   (IF(s->mod, MV1(s->mod, "unsubscribe:", id, s->sub)),
		    mak4_assign(&s->sub, 0)));
		pv_hub_del(o);
	} else {
		id *ps[] = { &s->mod, &s->tsk, &s->ast, &s->dp,     &s->dt,
		             &s->err, &s->bgl, &s->cfg, &s->mar_dir };
		pv_v(o, sel_registerName("stop"));
		mak4_rel((id)s->wk);
		s->wk = NULL;
		pv_clock_teardown(o);
		IF(s->bg, (CGImageRelease(s->bg), s->bg = 0));
		REP(i, 9) mak4_assign(ps[i], 0);
		mak4_assign_block(&s->tcb, 0);
		MSUPER(void, o, CLS("NSView"), c);
	}
}

static Class
ipv(void *st, uintptr_t a)
{
	static const struct mak4_method_spec ms[] = {
		E(pinit, "@@:@@|initWithRoot:model:"),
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
		E(vsz, "setFrameSize:"),
		E(pintr, "intrinsicContentSize"),
		E(play, "layout"),
		E(ryes1, "acceptsFirstMouse:"),
		E(pv_v, "v@:|dealloc viewDidChangeBackingProperties "
		        "updateLayer start stop")
	};
	return (void)st, (void)a,
	       pvc ? pvc :
	             (pvc = mak4_define_class_spec(
			      "NSView", "MAK4PanelPreview", sizeof(struct pvd),
			      ms, sizeof(ms) / sizeof(*ms), (&pvo)));
}

Class
mak4_panel_preview_class(void)
{
	return ipv(0, 0);
}
MAK4_CLASS_STUB(mak4_panel_preview_stub, "MAK4PanelPreview", ipv);
__attribute__((constructor)) static void
reg_pv(void)
{
	IF(objc_getClass("NSView"),
	   (mak4_panel_clock_view_class(), ipv(0, 0)));
}
static void
sloop(void *ctx)
{
	SEL s = sel_registerName(
		"otherEventWithType:location:modifierFlags:timestamp:"
		"windowNumber:context:subtype:data1:data2:");
	id ev = ((id (*)(id, SEL, UL, CGPoint, UL, double, long, id, short,
	                 long, long))objc_msgSend)(
		CLS("NSEvent"), s, 15, CGPointZero, 0, 0, 0, 0, 0, 0, 0);
	(void)ctx, MV1(NSApp, "stop:", id, 0);
	MV2(NSApp, "postEvent:atStart:", id, ev, BOOL, NO);
}
void
runUntilStopped(double dur)
{
	static const int sigs[3] = { SIGINT, SIGTERM, SIGHUP };
	void (*old[3])(int);
	dispatch_source_t srcs[3];
	id exp = 0;
	int i;
	REP(i, 3)
	{
		old[i] = signal(sigs[i], SIG_IGN);
		srcs[i] = dispatch_source_create(DISPATCH_SOURCE_TYPE_SIGNAL,
		                                 (uintptr_t)sigs[i], 0,
		                                 dispatch_get_main_queue());
		dispatch_source_set_event_handler_f(srcs[i], sloop);
		dispatch_resume(srcs[i]);
	}
	IF(dur > 0, exp = tmr(dur, ^(id t) {
		      (void)t, sloop(0);
		    }));
	MV(NSApp, "run");
	IF(exp, MV(exp, "invalidate"));
	REP(i, 3)
	{
		mak4_cancel_source(&srcs[i]);
		signal(sigs[i], old[i]);
	}
}
int
runPanelPreview(id root, int h, double dur)
{
	static const char *wb[4] = { "setReleasedWhenClosed:",
	                             "setHidesOnDeactivate:", "setOpaque:",
	                             "setHasShadow:" };
	id scr, mod, vw, win, obs, cfg;
	uint32_t disp;
	CGRect v;
	void (^scb)(id);
	int i, bot, rc = 1;
	IF(h < 20 || h > 256,
	   mak4_raise(NSInvalidArgumentException,
	              "Preview height must be 20..256 points"));
	MC("NSApplication", "sharedApplication");
	MSG1(BOOL, NSApp, "setActivationPolicy:", long, 2);
	IF(!(scr = MC("NSScreen", "mainScreen")),
	   mak4_raise(NSInvalidArgumentException, "No display available"));
	v = MRECT(scr, "visibleFrame");
	cfg = mak4_surface_configuration(root, 0);
	IF(!mak4_kind(cfg, "NSDictionary"), cfg = 0);
	bot = cfg &&
	      mak4_surface_config(cfg).location == MAK4_PANEL_LOCATION_BOTTOM;
	mod = MID((id)mak4_dock_items_class(), "new");
	vw = MSG2(id, MID((id)ipv(0, 0), "alloc"), "initWithRoot:model:", id,
	          root, id, mod);
	IF(cfg, MV1(vw, "setSurfaceConfiguration:", id, cfg));
	win = MSG4(id, MID(CLS("NSPanel"), "alloc"),
	           "initWithContentRect:styleMask:backing:defer:", CGRect,
	           CGRectMake(CGRectGetMinX(v),
	                      bot ? CGRectGetMinY(v) : CGRectGetMaxY(v) - h,
	                      v.size.width, h),
	           UL, 1UL << 7, UL, 2, BOOL, NO);
	REP(i, 4) MV1(win, wb[i], BOOL, NO);
	MV1(win, "setBackgroundColor:", id, MC("NSColor", "clearColor"));
	MV1(win, "setLevel:", long, 3);
	MV1(win, "setCollectionBehavior:", UL, 0x152);
	MV1(win, "setContentView:", id, vw);
	MV(vw, "start");
	MV(vw, "layoutSubtreeIfNeeded");
	if (!MB(vw, "contentFits")) {
		fputs("Panel tasks do not fit this display at the requested "
		      "height. Try a smaller height.\n",
		      stderr);
		goto out;
	}
	disp = mak4_screen_display(scr);
	scb = ^(id note) {
	  id scrs = mak4_screens(), tgt = 0, c;
	  UL j, n = mak4_count(scrs);
	  for ((void)note, j = 0; j < n && !tgt; j++)
		  IF(mak4_screen_display((c = mak4_at(scrs, j))) == disp,
		     tgt = c);
	  RETV(!tgt && !(tgt = MC("NSScreen", "mainScreen")));
	  MV2(win, "setFrame:display:", CGRect,
	      CGRectMake(CGRectGetMinX(MRECT(tgt, "visibleFrame")),
		         bot ? CGRectGetMinY(MRECT(tgt, "visibleFrame")) :
		               CGRectGetMaxY(MRECT(tgt, "visibleFrame")) - h,
		         MRECT(tgt, "visibleFrame").size.width, h),
	      BOOL, YES),
		  MV1(vw, "setNeedsLayout:", BOOL, YES);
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
	runUntilStopped(dur);
	MV1(mak4_nc(), "removeObserver:", id, obs);
	MV1(win, "orderOut:", id, 0);
	mak4_panel_cache_clear();
	rc = 0;
out:
	return MV(vw, "stop"), MV(win, "close"), CFRelease(win), CFRelease(vw),
	       mak4_rel(mod), rc;
}
