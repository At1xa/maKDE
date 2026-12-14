#include <ApplicationServices/ApplicationServices.h>
#include <Block.h>
#include <IOSurface/IOSurface.h>
#include <dispatch/dispatch.h>
#include <limits.h>
#include <math.h>
#include <objc/message.h>
#include <pthread.h>
#include <ptrauth.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../image.h"
#include "../lru.h"
#include "../menubar/popup-anchor.h"
#include "../menubar/popup-place.h"
#include "../menubar/remote.h"
#include "../objc-hook.h"
#include "../objc.h"
#include "ax-menu-view.h"
#include "composition-cache.h"
#include "fade-sources.h"
#include "menu-query.h"
#include "remote-view.h"
#include "retired-keys.h"
#include "source-layout-state.h"
#include "source-layout.h"
#include "tray-accessibility.h"
#include "tray-applets.h"
#include "tray-expander.h"
#include "window-query.h"

typedef struct __TISInputSource *TISRef;
typedef unsigned long UL;
typedef struct mak4_menu_query MQY;
typedef CFDictionaryRef CD;
typedef CFArrayRef CA;
typedef AXUIElementRef AXE;
extern const CFStringRef kTISPropertyInputSourceCategory,
	kTISCategoryKeyboardInputSource,
	kTISPropertyInputSourceIsSelectCapable, kTISPropertyLocalizedName,
	kTISNotifyEnabledKeyboardInputSourcesChanged;
extern CA TISCreateInputSourceList(CD, Boolean);
extern TISRef TISCopyCurrentKeyboardInputSource(void);
extern void *TISGetInputSourceProperty(TISRef, CFStringRef);
extern OSStatus TISSelectInputSource(TISRef);
extern id NSFontAttributeName, NSStringFromRect(CGRect),
	NSStringFromSize(CGSize);
extern const id kCAGravityCenter, kCAGravityResize;

struct fp {
	uint32_t win;
	pid_t pid;
};
struct fd {
	struct fp *decl, *acc;
	size_t nd, na;
	int dirty, pend;
};
struct ld {
	id sent;
	uint64_t gen;
};
struct cc {
	id ch, tray, col;
	double edge, sp;
	CGRect area;
};
struct mak4_menu_query {
	int stop, refs;
	void (^fin)(CA);
};
struct mact {
	pthread_mutex_t lk;
	dispatch_queue_t q;
	dispatch_group_t grp;
	AXE pr;
	uint64_t gen;
	int sent;
};
struct ax_it {
	CFStringRef ttl;
	AXE el;
	CGRect r;
	double th;
	long idx;
	int en;
	id l;
	CGImageRef img[2];
};
struct axd {
	struct mact *act;
	id fnt, fg, hi, ot, port;
	double left, sc, off, oh;
	struct ax_it *it;
	size_t n;
	pid_t own;
	long win, open, hov;
	int ho;
	void (^pop_prepare)(pid_t, uint64_t);
};
struct rvd {
	TrayCell *cell;
	mak4_wbox wk;
	pid_t own;
	long win;
	id port, px, ap, ic, lb, col;
	double sc;
	int rst, itr, hov, bot, act;
	BOOL (^scmd)(const char *, id);
	CGFloat (^edge)(void);
	CGFloat (^spacing)(void);
	void (^pop_prepare)(pid_t, uint64_t);
	BOOL (^pop_open)(id, double);
};
static Class cls[5];
static ptrdiff_t off[5];
static CFArrayRef tis_cache;
static int tis_obs;
#define D(o, k, T) ((T *)((char *)(o) + off[k]))
#define FD(o) D(o, 0, struct fd)
#define LD(o) D(o, 1, struct ld)
#define CC(o) ((o) ? D(o, 2, struct cc) : 0)
#define AX(o) D(o, 3, struct axd)
#define RV(o) D(o, 4, struct rvd)
#define ISAX(o) (object_getClass(o) == cls[3])
#define S(n) sel_registerName(n)
#define Q(n) sel_isEqual(c, S(n))
#define SUP mak4_tray_accessible_view_class()
#define NSV CLS("NSView")
#define AL(c) MID(CLS(c), "alloc")
#define S1(o, m, v) MV1(o, m, id, v)
#define SB(o, m, v) MV1(o, m, BOOL, v)
#define SF(o, m, v) MV1(o, m, CGFloat, v)
#define SL(o, m, v) MV1(o, m, long, v)
#define OB(d, k) MSG1(id, d, "objectForKey:", id, k)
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
#define CF(p) CFRelease(p)
#define RT(p) ((void *)CFRetain(p))
#define REL(p) IF(p, CF(p))
#define RIMG(p) IF(p, (CGImageRelease(p), (p) = 0))
#define OSTR(v) (mak4_kind(v, "NSString") ? (v) : 0)
#define NSVAL(v) (mak4_kind(v, "NSValue") && !mak4_kind(v, "NSNumber"))
#define TK(s) ((s)->rst || (s)->itr)
#define KB(s) (!mak4_length((s)->port) && mak4_eqs((s)->ap, "keyboard"))
#define AT(a, i) CFArrayGetValueAtIndex(a, i)
#define CN(a) CFArrayGetCount(a)
#define DG(d, k) CFDictionaryGetValue(d, k)
#define I64(d, k, o) \
        (DG(d, k) && CFNumberGetValue(DG(d, k), kCFNumberSInt64Type, o))
#define ACB &kCFTypeArrayCallBacks
#define CFMA(n) CFArrayCreateMutable(0, n, ACB)
#define CFD(k, v, n)                                                   \
        CFDictionaryCreate(0, k, v, n, &kCFTypeDictionaryKeyCallBacks, \
                           &kCFTypeDictionaryValueCallBacks)
#define MQ dispatch_get_main_queue()
#define RC(x, y, w, h) CGRectMake(x, y, w, h)
#define HAS(r, p) CGRectContainsPoint(r, p)
#define LR(o) MID(o, "layer")
#define MDICT MC("NSMutableDictionary", "new")
#define CVT(o, p, v) \
        MSG2(CGPoint, o, "convertPoint:fromView:", CGPoint, p, id, v)
#define FNT(s)              \
        ((s)->fnt ?         \
                 (s)->fnt : \
                 MSG1(id, CLS("NSFont"), "menuBarFontOfSize:", CGFloat, 14))
#define TRK(o, r, op, u)                                                    \
        MSG4(id, AL("NSTrackingArea"),                                      \
             "initWithRect:options:owner:userInfo:", CGRect, r, UL, op, id, \
             o, id, u)
#define E(f, s) { (IMP)(f), s }
#define QREL(q)                                                  \
        IF(!__atomic_sub_fetch(&(q)->refs, 1, __ATOMIC_ACQ_REL), \
           (IF((q)->fin, Block_release((q)->fin)), free(q)))

static Class
dcls(int k, const char *sup, const char *nm, size_t sz,
     const struct mak4_method_spec *m, size_t n)
{
	if (!cls[k])
		cls[k] = mak4_define_class_spec(sup, nm, sz, m, n, &off[k]);
	return cls[k];
}
static dispatch_queue_t
ax_menu_q(void)
{
	static dispatch_queue_t q;
	static dispatch_once_t once;
	dispatch_once(&once, ^{
	  q = dispatch_queue_create("org.mak4.menu-actions",
		                    dispatch_queue_attr_make_with_qos_class(
					    DISPATCH_QUEUE_SERIAL,
					    QOS_CLASS_USER_INTERACTIVE, 0));
	});
	return q;
}
static void
tis_changed(CFNotificationCenterRef c, void *obs, CFNotificationName n,
            const void *obj, CFDictionaryRef info)
{
	(void)c, (void)obs, (void)n, (void)obj, (void)info;
	REL(tis_cache), tis_cache = 0;
}
static CFArrayRef
tis_sources(void)
{
	const void *ks[2] = { kTISPropertyInputSourceCategory,
	                      kTISPropertyInputSourceIsSelectCapable },
		   *vs[2] = { kTISCategoryKeyboardInputSource,
		              kCFBooleanTrue };
	CD f;
	if (!tis_obs && (tis_obs = 1))
		CFNotificationCenterAddObserver(
			CFNotificationCenterGetDistributedCenter(), &tis_obs,
			tis_changed,
			kTISNotifyEnabledKeyboardInputSourcesChanged, 0, 4);
	if (!tis_cache && (f = CFD(ks, vs, 2)))
		tis_cache = TISCreateInputSourceList(f, false), CF(f);
	return tis_cache;
}
FN(static double, win_scale, (id o), id w = MID(o, "window");
   return w ? MD(w, "backingScaleFactor") : 0;)
FN(static void, set_layer_img, (id l, id img, id grav, double sc),
   S1(l, "setContents:", img);
   S1(l, "setContentsGravity:", grav); SF(l, "setContentsScale:", sc);)
FN(static CA, ax_children, (AXE el, mak4_menu_attribute attr),
   CFTypeRef ch = 0;
   return !attr(el, kAXChildrenAttribute, &ch) && ch &&
                          CFGetTypeID(ch) == CFArrayGetTypeID() ?
                  (CA)ch :
                  (REL(ch), (CA)0);)
FN(static BOOL, ryes1, (id o, SEL c, id e), return (void)o, (void)c, (void)e,
   YES;)
FN(static void, tclr, (id o), id as = MID(o, "trackingAreas"), a;
   UL i, n = mak4_count(as);
   REP(i, n) IF(MID((a = mak4_at(as, i)), "owner") == o,
                S1(o, "removeTrackingArea:", a));)
FN(
	static void, ns_v, (id o, SEL c), Class k = object_getClass(o);
	if (Q("clear")) {
		IF(LD(o)->sent, MV(LD(o)->sent, "removeAllObjects"));
		LD(o)->gen++;
		return;
	} if (k == cls[0]) free(FD(o)->decl),
	free(FD(o)->acc), FD(o)->decl = FD(o)->acc = 0;
	else if (k == cls[1]) A(&LD(o)->sent, 0);
	else A(&CC(o)->ch, 0), A(&CC(o)->tray, 0), A(&CC(o)->col, 0);
	MSUPER(void, o, CLS("NSObject"), c);)
FN(static int, idv, (id v, uint64_t mx, uint64_t *o), double n;
   RET(!mak4_kind(v, "NSNumber"), 0); n = mak4_double(v);
   RET(!isfinite(n) || n <= 0 || n > (double)mx || floor(n) != n, 0);
   return IF(o, *o = (uint64_t)n), 1;)
FN(static int, fpc, (const void *a, const void *b), const struct fp *x = a,
   *y = b;
   return x->win != y->win ? (x->win > y->win) - (x->win < y->win) :
                             (x->pid > y->pid) - (x->pid < y->pid);)
FN(id, mak4_fade_sources_create, (void),
   static const struct mak4_method_spec ms[] = { E(ns_v, "dealloc") };
   Class c = dcls(0, "NSObject", "MAK4FadeSources", sizeof(struct fd), ms, 1);
   return c ? mak4_ar(MID(MID((id)c, "alloc"), "init")) : 0;)
FN(void, mak4_fade_sources_set_pending, (id o, int p),
   IF(o, FD(o)->pend = p != 0);)
int
mak4_fade_sources_update(id o, id surf)
{
	struct fd *s;
	struct fp *raw = 0, *acc = 0, *t;
	size_t nr = 0, cap = 0, nd = 0, na = 0, i, j, nc;
	id ks, po, grp, it, rst;
	UL ki, kn, gi, gn;
	uint64_t pv, wv;
	CA snap = 0;
	CFMutableArrayRef q;
	int rt = 0, ch;
	RET(!o, 0);
	s = FD(o), ks = surf ? MID(surf, "allKeys") : 0;
	for (ki = 0, kn = mak4_count(ks); ki < kn; ki++) {
		po = mak4_at(ks, ki), grp = OB(surf, po);
		if (!idv(po, INT_MAX, &pv) || !mak4_kind(grp, "NSArray"))
			continue;
		for (gi = 0, gn = mak4_count(grp); gi < gn; gi++) {
			it = mak4_at(grp, gi), rst = G(it, "raster");
			if (!mak4_kind(it, "NSDictionary") ||
			    (rst && !mak4_kind(rst, "NSNumber")) ||
			    mak4_flag(rst) ||
			    !idv(G(it, "context"), UINT32_MAX, 0) ||
			    !idv(G(it, "window"), UINT32_MAX, &wv))
				continue;
			if (nr == cap) {
				nc = cap ? cap * 2 : 16;
				if (!(t = realloc(raw, nc * sizeof(*t))))
					break;
				raw = t, cap = nc;
			}
			raw[nr++] = (struct fp){ (uint32_t)wv, (pid_t)pv };
		}
	}
	if (nr) {
		qsort(raw, nr, sizeof(*raw), fpc);
		for (i = 0; i < nr; i = j) {
			int cf = 0;
			for (j = i + 1; j < nr && raw[j].win == raw[i].win;
			     j++)
				cf |= raw[j].pid != raw[i].pid;
			IF(!cf, raw[nd++] = raw[i]);
		}
	}
	RET(!s->dirty && nd == s->nd &&
	            (!nd || !memcmp(raw, s->decl, nd * sizeof(*raw))),
	    (free(raw), s->pend));
	if (nd && (q = CFMA((CFIndex)nd))) {
		for (i = 0; i < nd; i++) {
			int64_t v = raw[i].win;
			CFNumberRef num =
				CFNumberCreate(0, kCFNumberSInt64Type, &v);
			IF(num, (CFArrayAppendValue(q, num), CF(num)));
		}
		snap = mak4_window_descriptions(q), CF(q);
	}
	acc = nd ? malloc(nd * sizeof(*acc)) : 0;
	if (nd && snap && acc) {
		CFIndex sn = CN(snap), si;
		for (i = 0; i < nd; i++) {
			int fn = 0;
			pid_t op = 0;
			for (si = 0; si < sn; si++) {
				CD inf = AT(snap, si);
				int64_t w = 0, p = 0;
				if (I64(inf, kCGWindowNumber, &w) &&
				    (uint32_t)w == raw[i].win &&
				    I64(inf, kCGWindowOwnerPID, &p))
					fn = 1, op = (pid_t)p;
			}
			fn &&op == raw[i].pid ? (void)(acc[na++] = raw[i]) :
						IF(!fn, rt = 1);
		}
	} else if (nd && acc)
		for (i = j = 0; i < nd && j < s->na;) {
			if (raw[i].win < s->acc[j].win)
				i++;
			else if (raw[i].win > s->acc[j].win)
				j++;
			else
				IF(raw[i].pid == s->acc[j].pid,
				   acc[na++] = raw[i]),
					i++, j++;
		}
	for (ch = na != s->na, i = 0; !ch && i < na; i++)
		ch = acc[i].win != s->acc[i].win;
	free(s->decl), free(s->acc), s->decl = raw, s->nd = nd;
	s->acc = acc, s->na = na, s->dirty = (nd && !snap) || rt, REL(snap);
	return ch ? (s->pend = 1) : s->pend;
}
FN(id, mak4_fade_sources_windows, (id o, uint64_t sp), struct fd *s;
   CFMutableStringRef r; size_t i;
   RET(!o || !(r = CFStringCreateMutable(0, 0)), 0);
   if ((s = FD(o), sp)) REP(i, s->na)
           CFStringAppendFormat(r, 0, CFSTR("%u %llu\n"), s->acc[i].win,
                                (unsigned long long)sp);
   return mak4_ar((id)r);)
FN(
	static CA, retk, (CD r, CFTypeRef c, int set), CFIndex i,
	n = r ? CFDictionaryGetCount(r) : 0;
	const void **ks; CFMutableArrayRef out = 0;
	RET(!n || !(ks = malloc((size_t)n * sizeof(*ks))), 0);
	CFDictionaryGetKeysAndValues(r, ks, 0); for (i = 0; i < n; i++) {
		if (c && (set ? CFSetContainsValue(c, ks[i]) :
		                CFDictionaryContainsKey(c, ks[i])))
			continue;
		if (!out && !(out = CFMA(0)))
			break;
		CFArrayAppendValue(out, ks[i]);
	} return free(ks),
						out;)
FN(CA, mak4_retired_set_keys, (CD r, CFSetRef c), return retk(r, c, 1);)
FN(CD, mak4_layout_placement,
   (CFTypeRef w, CFTypeRef f, CFTypeRef sc, CFTypeRef sp, CFTypeRef pop,
    CFTypeRef cell, int vis, int dr),
   const void *ks[8] = { CFSTR("window"), CFSTR("frame"), CFSTR("visible"),
                         CFSTR("scale") };
   const void *vs[8] = { w, f, vis ? kCFBooleanTrue : kCFBooleanFalse, sc };
   CFIndex n = 4; IF(sp, (ks[n] = CFSTR("popupSpacing"), vs[n++] = sp));
   IF(pop, (ks[n] = CFSTR("popup"), vs[n++] = pop));
   IF(cell, (ks[n] = CFSTR("cell"), vs[n++] = cell));
   IF(dr || !vis, (ks[n] = CFSTR("drawn"),
                   vs[n++] = dr ? kCFBooleanTrue : kCFBooleanFalse));
   return CFD(ks, vs, n);)
FN(int, mak4_layout_has_window, (CA ps, CFTypeRef win), CFIndex i, n = CN(ps);
   REP(i, n) RET(DG(AT(ps, i), CFSTR("window")) &&
                         CFEqual(DG(AT(ps, i), CFSTR("window")), win),
                 1);
   return 0;)
FN(static void, l_forget, (id o, SEL c, id p),
   IF(((void)c, p),
      (IF(LD(o)->sent, mak4_del(LD(o)->sent, p)), LD(o)->gen++));)
static void
l_pub(id o, SEL c, id lays, BOOL (^snd)(id, id))
{
	struct ld *s = LD(o);
	CA ret;
	CFIndex ri, rc;
	uint64_t gen;
	id ks, p, fs, wire, f, enc, v, ns;
	UL i, n, j, fn;
	IF(((void)c, !s->sent), s->sent = MDICT);
	if ((ret = retk((CD)s->sent, (CD)lays, 0))) {
		rc = CN(ret);
		REP(ri, rc)
		IF(!lays || !OB(lays, (p = (id)AT(ret, ri))),
		   l_forget(o, 0, p));
		CF(ret);
	}
	gen = ++s->gen, ks = lays ? MID(lays, "allKeys") : 0,
	n = mak4_count(ks);
	for (i = 0; i < n && gen == s->gen; i++) {
		p = mak4_at(ks, i), fs = OB(lays, p);
		if (mak4_eq(OB(s->sent, p), fs))
			continue;
		ns = MSG2(id, AL("NSArray"), "initWithArray:copyItems:", id,
		          fs, BOOL, YES);
		wire = MC("NSMutableArray", "new");
		for (j = 0, fn = mak4_count(fs); j < fn; j++) {
			f = mak4_at(fs, j), enc = MID(f, "mutableCopy");
			IF(NSVAL((v = G(f, "frame"))),
			   mak4_put(enc, "frame",
			            NSStringFromRect(MRECT(v, "rectValue"))));
			IF(NSVAL((v = G(f, "cell"))),
			   mak4_put(enc, "cell",
			            NSStringFromSize(
					    MSG(CGSize, v, "sizeValue"))));
			mak4_add(wire, enc), CF(enc);
		}
		IF(snd && snd(p, wire) && gen == s->gen && ns,
		   mak4_set(s->sent, p, ns));
		CF(wire), mak4_rel(ns);
	}
}
FN(static Class, ilay, (void *st, uintptr_t a),
   static const struct mak4_method_spec ms[] = { E(ns_v, "v@:|dealloc clear"),
                                                 E(l_forget,
                                                   "v@:@|forgetPort:"),
                                                 E(l_pub,
                                                   "v@:@@?|publish:sender:") };
   return (void)st, (void)a,
          dcls(1, "NSObject", "MAK4SourceLayouts", sizeof(struct ld), ms, 3);)
MAK4_CLASS_STUB(mak4_source_layouts_stub, "MAK4SourceLayouts", ilay);
FN(
	static struct cc *, c_get, (id p, int cr),
	static const struct mak4_method_spec ms[] = { E(ns_v, "dealloc") };
	SEL k = S("mak4CompositionCache"); id b; Class c; RET(!p, 0);
	if (!(b = mak4_assoc(p, k)) && cr) {
		c = dcls(2, "NSObject", "MAK4CompositionCache_",
		         sizeof(struct cc), ms, 1);
		RET(!c || !(b = MID(MID((id)c, "alloc"), "init")), 0);
		CC(b)->edge = NAN, mak4_setassoc(p, k, b), CF(b);
	} return CC(b);)
FN(int, mak4_panel_tray_changed, (id p, id it, CGRect ar, id col),
   struct cc *s = c_get(p, 1);
   RET(!s, 1); RET(s->tray && (s->tray == it || mak4_eq(s->tray, it)) &&
                           CGRectEqualToRect(s->area, ar) &&
                           (s->col == col || mak4_eq(s->col, col)),
                   0);
   return A(&s->tray, it), s->area = ar, A(&s->col, col), 1;)
FN(id, mak4_panel_child, (id p, id k, id (^cr)(void)),
   struct cc *s = c_get(p, 0);
   id ch = s && s->ch ? OB(s->ch, k) : 0;
   RET(ch && MID(ch, "superview") == p && mak4_eq(MID(ch, "identifier"), k),
       ch);
   IF(s && s->ch, mak4_del(s->ch, k));
   if (cr && (ch = cr()) && (s = c_get(p, 1))) IF(!s->ch, s->ch = MDICT),
   S1(ch, "setIdentifier:", k), S1(p, "addSubview:", ch),
   mak4_set(s->ch, k, ch);
   return ch;)
FN(
	void, mak4_panel_remove_children, (id p, id want),
	struct cc *s = c_get(p, 0);
	CA ret; CFIndex i, n; id k, ch;
	RETV(!s || !s->ch || !(ret = retk((CD)s->ch, (CFSetRef)want, 1)));
	for (i = 0, n = CN(ret); i < n; i++) {
		if (mak4_has(want, (k = (id)AT(ret, i))) ||
		    !(ch = OB(s->ch, k)))
			continue;
		CFRetain(ch);
		IF(MID(ch, "superview") == p, MV(ch, "removeFromSuperview"));
		IF(OB(s->ch, k) == ch, mak4_del(s->ch, k));
		CF(ch);
	} CF(ret);)
FN(void, mak4_panel_popup_set, (id w, CGFloat e, CGFloat sp),
   struct cc *s = c_get(w, 1);
   IF(s, (s->edge = e, s->sp = sp));)
FN(CGFloat, mak4_panel_popup_edge, (id w), struct cc *s = c_get(w, 0);
   return s ? s->edge : NAN;)
FN(CGFloat, mak4_panel_popup_spacing, (id w), struct cc *s = c_get(w, 0);
   return s ? s->sp : 0;)
MQY *
mak4_menu_query_start(pid_t pid, mak4_menu_attribute attr, void (^fin)(CA))
{
	MQY *q = calloc(1, sizeof(*q));
	dispatch_queue_t gq =
		dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE, 0);
	IF(!q, abort()), q->refs = 2, q->fin = fin ? Block_copy(fin) : 0;
	dispatch_async(gq, ^{
	  AXE app = AXUIElementCreateApplication(pid);
	  CFMutableArrayRef res = CFMA(0);
	  CFTypeRef bar = 0, ch = 0, t, e;
	  CFTypeID st = CFStringGetTypeID(), bt = CFBooleanGetTypeID();
	  CFIndex i, n;
	  const void *ks[] = { CFSTR("element"), CFSTR("title"),
		               CFSTR("enabled") };
	  const void *ak[] = { kAXTitleAttribute, kAXEnabledAttribute };
	  CA attrs = attr == AXUIElementCopyAttributeValue ?
		             CFArrayCreate(0, ak, 2, ACB) :
		             0;
	  IF(!res, abort()), AXUIElementSetMessagingTimeout(app, .5);
	  if (!attr(app, kAXMenuBarAttribute, &bar) && bar &&
	      (ch = ax_children((void *)bar, attr)))
		  for (i = 0, n = CN(ch); i < n; i++) {
			  AXE el = (void *)AT(ch, i);
			  CA vals = 0;
			  t = e = 0;
			  if (attrs &&
			      !AXUIElementCopyMultipleAttributeValues(
				      el, attrs, 0, &vals) &&
			      vals && CN(vals) == 2)
				  t = AT(vals, 0), e = AT(vals, 1);
			  else
				  REL(vals), vals = 0,
					     attr(el, kAXTitleAttribute, &t),
					     attr(el, kAXEnabledAttribute, &e);
			  if (t && CFGetTypeID(t) == st &&
			      CFStringGetLength(t) &&
			      !CFEqual(t, CFSTR("Apple"))) {
				  const void *vs[] = {
					  el, t,
					  e && CFGetTypeID(e) == bt ?
						  e :
						  kCFBooleanTrue
				  };
				  CD it = CFD(ks, vs, 3);
				  IF(!it, abort()),
					  CFArrayAppendValue(res, it), CF(it);
			  }
			  vals ? CF(vals) : (REL(t), REL(e));
		  }
	  REL(attrs), REL(ch), REL(bar), CF(app);
	  dispatch_async(MQ, ^{
	    IF(!__atomic_load_n(&q->stop, __ATOMIC_ACQUIRE) && q->fin,
	       q->fin(res)),
		    CF(res), QREL(q);
	  });
	});
	return q;
}
FN(void, mak4_menu_query_stop, (MQY * q),
   IF(q && !__atomic_exchange_n(&q->stop, 1, __ATOMIC_ACQ_REL), QREL(q));)
static void
acancel(struct mact *a)
{
	AXE pr;
	int sent;
	RETV(!a);
	pthread_mutex_lock(&a->lk);
	a->gen++, pr = a->pr, a->pr = 0, sent = a->sent, a->sent = 0;
	pthread_mutex_unlock(&a->lk);
	RETV(!pr || (!sent && (CF(pr), 1)));
	dispatch_group_async(a->grp, a->q, ^{
	  CA ch = ax_children(pr, AXUIElementCopyAttributeValue);
	  CFIndex i, n = ch ? CN(ch) : 0;
	  REP(i, n)
	  AXUIElementPerformAction((void *)AT(ch, i), kAXCancelAction);
	  REL(ch), CF(pr);
	});
}
static void
ax_free_items(struct ax_it *it, size_t n, int all)
{
	size_t i;
	for (i = 0; i < n; i++) {
		RIMG(it[i].img[0]), RIMG(it[i].img[1]), it[i].th = 0;
		IF(all, (REL(it[i].ttl), REL(it[i].el),
		         IF(it[i].l, (MV(it[i].l, "removeFromSuperlayer"),
		                      CF(it[i].l)))));
	}
	IF(all, free(it));
}
#define axdrop(s, all)                          \
        (ax_free_items((s)->it, (s)->n, (all)), \
         IF((all), ((s)->it = 0, (s)->n = 0)))
FN(static id, vinit, (id o, SEL c, CGRect f), int ax = ISAX(o);
   struct mact * a;
   RET(!(o = MSUPER1(id, o, ax ? objc_getClass("NSView") : SUP, c, CGRect, f)),
       0);
   SB(o, "setWantsLayer:", YES); SL(o, "setLayerContentsRedrawPolicy:", 1);
   RET(!ax, (RV(o)->wk = mak4_wbox_new(o), o)); AX(o)->hov = AX(o)->open = -1;
   RET(!(a = calloc(1, sizeof(*a))), (CF(o), (id)0));
   pthread_mutex_init(&a->lk, NULL); a->q = ax_menu_q();
   return a->grp = dispatch_group_create(), AX(o)->act = a, o;)
FN(static BOOL, vbool, (id o, SEL c), struct rvd *r; id l;
   RET(Q("wantsUpdateLayer") || Q("isOpaque") || Q("isAccessibilityElement"),
       Q("wantsUpdateLayer"));
   RET(ISAX(o), AX(o)->ho != 0); r = RV(o);
   RET(Q("raster") || Q("interactive") || Q("acceptsFirstResponder"),
       (Q("raster")      ? r->rst :
        Q("interactive") ? r->itr :
                           TK(r)) != 0);
   return r->ap && (l = LR(o)) &&
          (MID(l, "contents") != 0 || (mak4_eqs(r->ap, "controlcenter") &&
                                       mak4_count(MID(l, "sublayers")) > 0));)
FN(static id, vget, (id o, SEL c), struct rvd *r; RET(ISAX(o), AX(o)->fg);
   r = RV(o); return Q("port")          ? r->port :
                     Q("pixels")        ? r->px :
                     Q("statusCommand") ? (id)r->scmd :
                     Q("popupEdge")     ? (id)r->edge :
                     Q("popupSpacing")  ? (id)r->spacing :
                     Q("popupPrepare")  ? (id)r->pop_prepare :
                     Q("popupOpen")     ? (id)r->pop_open :
                                          r->ap;)
FN(static id, vhit, (id o, SEL c, CGPoint pt), struct axd *s; CGPoint p;
   size_t i;
   RET(((void)c, !ISAX(o)), TK(RV(o)) && HAS(mak4_frame(o), pt) ? o : 0);
   s = AX(o), p = CVT(o, pt, MID(o, "superview"));
   REP(i, s->n) RET(HAS(s->it[i].r, p), o); return 0;)
FN(static CGFloat, axgf, (id o, SEL c), struct axd *s = AX(o);
   return Q("contentLeft") ? s->left :
          s->n             ? CGRectGetMaxX(s->it[s->n - 1].r) :
                             0;)
FN(static void, axsl, (id o, SEL c, CGFloat v), (void)c; AX(o)->left = v;)
FN(static void, axsz, (id o, SEL c, CGSize sz),
   double pr = mak4_bounds(o).size.height;
   MSUPER1(void, o, NSV, c, CGSize, sz);
   IF(sz.height != pr, (axdrop(AX(o), 0), DSP(o)));)
#define AX_LRU_CAP 32
struct ax_title_entry {
	CFStringRef ttl;
	size_t pw;
	double sc, th;
	int capped;
	void *font;
	CGColorRef col;
	CGImageRef img;
};
static struct ax_title_entry ax_lru[AX_LRU_CAP];
static size_t ax_lru_count;
static CGImageRef
axren(struct axd *s, struct ax_it *it, int hi, double sc)
{
	double h = it->r.size.height, th;
	size_t pw = (size_t)ceil(it->r.size.width * sc), ph, i;
	CGContextRef ctx;
	id col = hi && s->hi ? s->hi :
	         s->fg       ? s->fg :
	                       MC("NSColor", "whiteColor");
	const void *fnt = FNT(s), *ks[2], *vs[2];
	CGColorRef cgcol = MSG(CGColorRef, col, "CGColor");
	CFIndex nk = 0;
	CD at;
	CFAttributedStringRef as;
	CFStringRef cp;
	CTLineRef ln;
	CGFloat asc = 0, dsc = 0;
	struct ax_title_entry tmp;
	RET(it->img[hi] || !pw || h <= 0, it->img[hi]);
	for (i = it->ttl ? ax_lru_count : 0; i-- > 0;) {
		struct ax_title_entry *e = &ax_lru[i];
		if (e->pw == pw && e->sc == sc &&
		    (e->capped ? e->th == h : e->th <= h) &&
		    !CFStringCompare(e->ttl, it->ttl, 0) &&
		    (e->font == fnt ||
		     (e->font && fnt && CFEqual(e->font, fnt))) &&
		    (e->col == cgcol ||
		     (e->col && cgcol &&
		      CGColorEqualToColor(e->col, cgcol)))) {
			it->th = e->th, it->img[hi] = CGImageRetain(e->img);
			mak4_lru_promote(ax_lru, sizeof(tmp), ax_lru_count, i,
			                 &tmp);
			return it->img[hi];
		}
	}
	IF(fnt, (ks[nk] = kCTFontAttributeName, vs[nk++] = fnt));
	IF(cgcol,
	   (ks[nk] = kCTForegroundColorAttributeName, vs[nk++] = cgcol));
	at = CFD(ks, vs, nk), as = CFAttributedStringCreate(0, it->ttl, at),
	REL(at);
	ln = CTLineCreateWithAttributedString(as), CF(as);
	CTLineGetTypographicBounds(ln, &asc, &dsc, 0);
	th = fmin(h, ceil(asc + dsc) + 4.0), ph = (size_t)ceil(th * sc);
	if (!ph || !(ctx = mak4_bitmap_ctx(pw, ph, 0, 0)))
		return CF(ln), (CGImageRef)0;
	it->th = th;
	CGContextScaleCTM(ctx, sc, sc),
		CGContextSetTextMatrix(ctx, CGAffineTransformIdentity);
	CGContextSetTextPosition(ctx, 6, round((th - asc - dsc) / 2.0 + dsc));
	CTLineDraw(ln, ctx), CF(ln),
		it->img[hi] = CGBitmapContextCreateImage(ctx);
	CGContextRelease(ctx);
	if (it->ttl && it->img[hi] && cgcol &&
	    (cp = CFStringCreateCopy(0, it->ttl))) {
		if (ax_lru_count == AX_LRU_CAP)
			REL(ax_lru[0].ttl), REL(ax_lru[0].font),
				IF(ax_lru[0].col,
				   CGColorRelease(ax_lru[0].col)),
				RIMG(ax_lru[0].img),
				mak4_lru_shift(ax_lru, sizeof(tmp),
				               AX_LRU_CAP),
				ax_lru_count--;
		ax_lru[ax_lru_count++] =
			(struct ax_title_entry){ cp,
			                         pw,
			                         sc,
			                         th,
			                         th >= h,
			                         fnt ? RT(fnt) : 0,
			                         CGColorRetain(cgcol),
			                         CGImageRetain(it->img[hi]) };
	}
	return it->img[hi];
}
static void
ax_v(id o, SEL c)
{
	struct axd *s = AX(o);
	id rt, l, a, inf;
	double sc;
	size_t i;
	if (Q("cancelMenu"))
		acancel(s->act);
	else if (Q("finishMenuWork"))
		IF(s->act, dispatch_group_wait(s->act->grp,
		                               dispatch_time(DISPATCH_TIME_NOW,
		                                             NSEC_PER_SEC)));
	else if (Q("viewDidChangeBackingProperties"))
		MSUPER(void, o, NSV, c), DSP(o);
	else if (Q("clear"))
		acancel(s->act),
			s->ho = 0, s->own = 0, s->open = -1, A(&s->ot, 0),
			A(&s->port, 0),
			IF(s->n, (axdrop(s, 1), s->hov = -1,
			          MV(o, "updateTrackingAreas"), DSP(o)));
	else if (Q("dealloc")) {
		struct mact *ma = s->act;
		id *ps[] = { &s->fnt, &s->fg, &s->hi, &s->ot, &s->port };
		mak4_assign_block(&s->pop_prepare, 0);
		if ((s->act = 0, ma))
			acancel(ma), dispatch_group_notify(ma->grp, ma->q, ^{
			  pthread_mutex_destroy(&ma->lk),
				  dispatch_release(ma->grp), free(ma);
			});
		for (axdrop(s, 1), i = 0; i < 5; i++)
			A(ps[i], 0);
		MSUPER(void, o, NSV, c);
	} else if (Q("updateTrackingAreas")) {
		tclr(o);
		REP(i, s->n)
		inf = MDICT, mak4_put(inf, "index", mak4_num_u(i)),
		a = TRK(o, s->it[i].r, 0x81, inf),
		S1(o, "addTrackingArea:", a), CF(a), CF(inf);
		MSUPER(void, o, NSV, c);
	} else if ((rt = LR(o))) {
		IF(s->sc != (sc = mak4_backing_scale(o, 0)),
		   (axdrop(s, 0), s->sc = sc));
		mak4_tx_begin();
		for (i = 0; i < s->n; i++) {
			struct ax_it *it = &s->it[i];
			int hi = it->en &&
			         ((long)i == s->hov || (long)i == s->open);
			CGImageRef img = axren(s, it, hi, sc);
			double th = it->th > 0 ? it->th : it->r.size.height;
			CGRect lf = RC(
				it->r.origin.x,
				it->r.origin.y +
					round((it->r.size.height - th) * 0.5),
				it->r.size.width, th);
			if (!it->l)
				l = MC("CALayer", "layer"),
				S1(l, "setActions:", mak4_no_layer_actions()),
				S1(rt, "addSublayer:", l), it->l = RT(l);
			mak4_set_frame_if(it->l, lf);
			set_layer_img(it->l, (id)img, kCAGravityResize, sc);
			MV1(it->l, "setOpacity:", float,
			    it->en ? 1.0f : 0.45f);
		}
		mak4_tx_commit();
	}
}
static void
ax_sync(id o)
{
	DSP(o), IF(LR(o), ax_v(o, S("updateLayer")));
}
static void
ax_fill(id o, id arr, int own, double ox, double h)
{
	struct axd *s = AX(o);
	const void *k = NSFontAttributeName, *fv = FNT(s);
	CD at = own ? 0 : CFD(&k, &fv, 1);
	double x = s->left, w;
	struct ax_it *old_it = s->it;
	size_t old_n = s->n;
	UL i, n;
	acancel(s->act);
	s->ho = 0, s->open = s->hov = -1, A(&s->ot, 0), A(&s->port, 0),
	s->it = 0, s->n = 0;
	if ((n = mak4_count(arr)) && (s->it = calloc(n, sizeof(*s->it))))
		for (s->n = n, i = 0; i < n; i++) {
			id t = mak4_at(arr, i), tl = G(t, "title"),
			   en = G(t, "enabled"),
			   el = own ? 0 : G(t, "element");
			struct ax_it *it = &s->it[i];
			it->ttl = RT(tl ? tl : STR(""));
			it->el = el ? RT(el) : 0,
			it->en = en ? mak4_flag(en) : 1;
			IF(i < old_n && old_it[i].l,
			   (it->l = old_it[i].l, old_it[i].l = 0));
			if (own)
				it->r = RC(mak4_double(G(t, "x")) + ox, 0,
				           mak4_double(G(t, "width")), h),
				it->idx = (long)i;
			else
				w = ceil(tl ? MSG1(CGSize, tl,
				                   "sizeWithAttributes:", id,
				                   (id)at)
				                         .width :
				              0) +
				    12,
				it->r = RC(x, 0, w, h), it->idx = -1, x += w;
		}
	ax_free_items(old_it, old_n, 1), IF(!s->n && old_n, DSP(o)), REL(at);
}
FN(static void, ax_own,
   (id o, SEL c, id tls, id port, long win, long op, CGFloat ox),
   struct axd *s = AX(o);
   id sup = MID(o, "superview"), w;
   double h = sup ? mak4_bounds(sup).size.height : 0; UL i; CGPoint ptr;
   if (((void)c, s->ho && (s->ot == tls || mak4_eq(s->ot, tls)) &&
                         (s->port == port || mak4_eq(s->port, port)) &&
                         s->win == win && s->off == ox &&
                         s->oh == h)) return IF(s->open != op,
                                                (s->open = op, ax_sync(o)));
   ax_fill(o, tls, 1, ox, h), C(&s->ot, tls), C(&s->port, port);
   s->ho = 1, s->win = win, s->open = op, s->off = ox, s->oh = h;
   w = MID(o, "window");
   ptr = w ? CVT(o, MSG(CGPoint, w, "mouseLocationOutsideOfEventStream"), 0) :
             CGPointMake(-1, -1);
   REP(i, s->n) IF(HAS(s->it[i].r, ptr), s->hov = (long)i);
   MV(o, "updateTrackingAreas"), ax_sync(o);)
static void
ax_id1(id o, SEL c, id v)
{
	struct axd *s = AX(o);
	size_t i;
	RETV(Q("setPanelAssets:"));
	if (Q("setPopupPrepare:"))
		mak4_assign_block(&s->pop_prepare, v);
	else if (Q("setFont:") || Q("setForeground:") ||
	         Q("setHighlightedText:")) {
		id *sl = Q("setFont:")       ? &s->fnt :
		         Q("setForeground:") ? &s->fg :
		                               &s->hi;
		IF(*sl != v && !mak4_eq(*sl, v),
		   (A(sl, v), axdrop(s, 0), ax_sync(o)));
	} else if (Q("mouseEntered:") || Q("mouseExited:")) {
		id a = MID(v, "trackingArea");
		long ix = mak4_int(G(a ? MID(a, "userInfo") : 0, "index"));
		Q("mouseEntered:") ? (s->hov = ix, DSP(o)) :
				     IF(s->hov == ix, (s->hov = -1, DSP(o)));
	} else if (Q("mouseDown:")) {
		CGPoint pt = CVT(o, MSG(CGPoint, v, "locationInWindow"), 0);
		char buf[96];
		for (i = 0; i < s->n; i++) {
			if (!HAS(s->it[i].r, pt) || !s->it[i].en)
				continue;
			if (s->pop_prepare) {
				void (^prep)(pid_t, uint64_t) =
					Block_copy(s->pop_prepare);
				prep(s->own, (uint64_t)(s->it[i].idx >= 0 ?
				                                s->it[i].idx :
				                                (long)i));
				Block_release(prep);
			}
			if (s->it[i].idx >= 0) {
				snprintf(buf, sizeof(buf), "%ld %ld %.6f",
				         s->win, s->it[i].idx,
				         MD(v, "timestamp"));
				mak4_remote_command(s->port, "remote-open",
				                    STR(buf));
			} else if (s->act && s->it[i].el) {
				struct mact *a = s->act;
				AXE el = s->it[i].el;
				uint64_t gen;
				acancel(a);
				pthread_mutex_lock(&a->lk);
				a->pr = RT(el), a->sent = 0, gen = a->gen;
				pthread_mutex_unlock(&a->lk), CFRetain(el);
				dispatch_group_async(a->grp, a->q, ^{
				  AXError err;
				  int go;
				  pthread_mutex_lock(&a->lk);
				  IF((go = gen == a->gen), a->sent = 1);
				  pthread_mutex_unlock(&a->lk);
				  if (go &&
				      (AXUIElementSetMessagingTimeout(el, 1),
				       (err = AXUIElementPerformAction(
						el, kAXPressAction))))
					  fprintf(stderr,
						  "Global menu accessibility "
						  "press failed: %d\n",
						  err);
				  CF(el);
				});
			}
			return;
		}
	} else
		ax_fill(o, v, 0, 0, mak4_bounds(o).size.height),
			MV(o, "updateTrackingAreas"), ax_sync(o);
}
FN(id, mak4_panel_tray_applet, (id it), id a = G(it, "applet");
   return mak4_kind(a, "NSString") && (tray_applets_known(mak4_cstr(a)) ||
                                       mak4_kind(G(it, "icon"), "NSString")) ?
                  a :
                  0;)
FN(static pid_t, rvgo, (id o, SEL c), return (void)c,
   ISAX(o) ? AX(o)->own : RV(o)->own;)
FN(static void, rvso, (id o, SEL c, pid_t v), (void)c;
   ISAX(o) ? (AX(o)->own = v) : (RV(o)->own = v);)
FN(static long, rvgw, (id o, SEL c), return (void)c, RV(o)->win;)
FN(static void, rvsw, (id o, SEL c, long v), (void)c; RV(o)->win = v;)
FN(static const char *, rvsh, (id o, SEL c), struct rvd *s = RV(o);
   RET(((void)c, mak4_eqs(s->ap, "controlcenter")),
       (s->ic ? mak4_eqs(s->ic, "arrow-up") : s->bot) ? "arrow-up" :
                                                        "arrow-down");
   return s->cell ? tray_cell_icon(s->cell) :
          s->ic   ? mak4_cstr(s->ic) :
                    "";)
FN(static BOOL, rvsend, (id o, const char *vb, id arg), struct rvd *s = RV(o);
   return s->scmd ? s->scmd(vb, arg) :
                    mak4_remote_command(s->port, vb, arg) != 0;)
int
mak4_remote_view_is_local_keyboard(id o)
{
	if (!o || !cls[4] || !MSG1(BOOL, o, "isKindOfClass:", id, (id)cls[4]))
		return 0;
	return KB(RV(o)) != 0;
}
id
mak4_remote_view_keyboard_popup(id o, struct mak4_popup_anchor *anchor_out)
{
	struct rvd *s;
	id srcs, win, scr, res;
	id __attribute__((cleanup(mak4_releasing))) cur = 0;
	id __attribute__((cleanup(mak4_releasing))) mn = 0;
	UL i, n;
	CGRect sl, sf;
	CGFloat ed, sp;
	int top;

	if (!mak4_remote_view_is_local_keyboard(o))
		return 0;
	s = RV(o);
	srcs = (id)tis_sources();
	win = MID(o, "window");
	scr = win ? MID(win, "screen") : 0;
	if (!mak4_count(srcs) || !win)
		return 0;
	cur = (id)TISCopyCurrentKeyboardInputSource();
	mn = MC("NSMenu", "new");
	for (i = 0, n = mak4_count(srcs); i < n; i++) {
		id src = mak4_at(srcs, i), it;
		id tl = (id)TISGetInputSourceProperty(
			(TISRef)src, kTISPropertyLocalizedName);
		if (!mak4_length(tl))
			continue;
		it = MSG3(id, mn, "addItemWithTitle:action:keyEquivalent:", id,
		          tl, SEL, S("selectInputSource:"), id, STR(""));
		S1(it, "setTarget:", o);
		S1(it, "setRepresentedObject:", src);
		SL(it, "setState:", mak4_eq(src, cur) ? 1 : 0);
	}
	if (!ML(mn, "numberOfItems"))
		return 0;
	sl = MSG1(CGRect, win, "convertRectToScreen:", CGRect,
	          MSG2(CGRect, o, "convertRect:toView:", CGRect,
	               mak4_bounds(o), id, 0));
	if (!scr)
		scr = mak4_screen_for_rect(sl);
	if (!scr)
		scr = MC("NSScreen", "mainScreen");
	if (!scr)
		return 0;
	sf = mak4_frame(scr);
	top = CGRectGetMidY(sl) >= CGRectGetMidY(sf);
	ed = s->edge ? s->edge() : mak4_panel_popup_edge(win);
	if (!isfinite(ed))
		ed = top ? CGRectGetMinY(sl) : CGRectGetMaxY(sl);
	sp = s->spacing ? s->spacing() : mak4_panel_popup_spacing(win);
	if (anchor_out) {
		anchor_out->slot = sl;
		anchor_out->screen = sf;
		anchor_out->edge = ed;
		anchor_out->spacing = popup_spacing_clamp(sp);
		anchor_out->top = top;
		anchor_out->align = MAK4_POPUP_ALIGN_CENTER;
	}
	res = mak4_ar(mn);
	mn = 0;
	return res;
}
static BOOL
rvsrc(id o, double ev_ts)
{
	__block BOOL res = NO;
	mak4_try_log("showInputSources", ^{
	  struct rvd *s = RV(o);
	  struct mak4_popup_anchor anchor;
	  id mn;
	  if (s->pop_open) {
		  BOOL (^open_blk)(id, double) = Block_copy(s->pop_open);
		  res = open_blk(o, ev_ts);
		  Block_release(open_blk);
		  return;
	  }
	  memset(&anchor, 0, sizeof(anchor));
	  if (!(mn = mak4_remote_view_keyboard_popup(o, &anchor)))
		  return;
	  res = mak4_popup_menu_present_anchored(mn, &anchor) != 0;
	});
	return res;
}
static BOOL
rvax(mak4_wbox w, id idn)
{
	id u = mak4_wbox_load(w), cmd;
	BOOL r;
	RET(!u, NO);
	cmd = idn ? mak4_tray_accessibility_command(RV(u)->win, idn) :
	            MID(mak4_integer(RV(u)->win), "stringValue");
	if (!idn && KB(RV(u)))
		r = rvsrc(u, 0.0);
	else {
		if (RV(u)->pop_prepare) {
			void (^prep)(pid_t, uint64_t) =
				Block_copy(RV(u)->pop_prepare);
			prep(RV(u)->own, (uint64_t)RV(u)->win);
			Block_release(prep);
		}
		r = rvsend(u, "remote-ax", cmd);
	}
	return CF(u), r;
}
static void
rv_v(id o, SEL c)
{
	struct rvd *s = RV(o);
	CGRect b;
	id l, a;
	double wsc, sc;
	CGImageRef im;
	UL i;
	RETV(Q("updateLayer"));
	if (Q("dealloc")) {
		id *ps[] = {
			&s->port, &s->px, &s->ap, &s->ic, &s->lb, &s->col
		};
		MV1(o, "setTrayPress:", void *, 0),
			MV1(o, "setTrayControlRequest:", void *, 0);
		mak4_rel((id)s->wk), s->wk = NULL, tray_cell_free(s->cell);
		mak4_assign_block(&s->scmd, 0), mak4_assign_block(&s->edge, 0),
			mak4_assign_block(&s->spacing, 0),
			mak4_assign_block(&s->pop_prepare, 0),
			mak4_assign_block(&s->pop_open, 0);
		REP(i, 6) A(ps[i], 0);
		MSUPER(void, o, SUP, c);
	} else if (Q("updateTrackingAreas")) {
		tclr(o);
		IF(TK(s), (a = TRK(o, CGRectZero, 0x281, 0),
		           S1(o, "addTrackingArea:", a), CF(a)));
		MSUPER(void, o, SUP, c);
	} else if (s->ap && !CGRectIsEmpty(b = mak4_bounds(o))) {
		wsc = win_scale(o),
		sc = wsc > 0 ? wsc : (s->sc > 0 ? s->sc : 1);
		if (mak4_eqs(s->ap, "controlcenter"))
			SB(o, "setWantsLayer:", YES),
				IF((l = LR(o)) && MID(l, "contents"),
				   S1(l, "setContents:", 0)),
				tray_expander_show(
					l, b.size.width, b.size.height, sc,
					s->ic ? mak4_eqs(s->ic, "arrow-up") :
						s->bot,
					s->hov);
		else if ((s->cell || (s->cell = tray_cell_new())) &&
		         (im = tray_cell_draw(
				  s->cell, mak4_cstr(s->ap), mak4_cstr(s->ic),
				  mak4_cstr(s->lb), b.size.width,
				  b.size.height, sc, s->hov,
				  s->col ? MSG(CGColorRef, s->col, "CGColor") :
					   0)))
			SB(o, "setWantsLayer:", YES),
				IF((l = LR(o)),
				   set_layer_img(l, (id)im, kCAGravityResize,
				                 sc)),
				CGImageRelease(im);
	}
}
static void
rvfwd(id o, id ev)
{
	struct rvd *s = RV(o);
	CGPoint pt;
	double dy = 0, dx = 0;
	long cl = 1, btn = 0;
	unsigned kc = 0;
	UL t, i, n;
	uint64_t m;
	char hex[129] = "-", arg[320];
	RETV(!TK(s));
	pt = CVT(o, MSG(CGPoint, ev, "locationInWindow"), 0);
	t = MSG(UL, ev, "type");
	if (KB(s)) {
		if (t == 1 && HAS(mak4_bounds(o), pt))
			rvsrc(o, MD(ev, "timestamp"));
		else if ((t == 3 || t == 25) && HAS(mak4_bounds(o), pt) &&
		         s->pop_prepare) {
			void (^prep)(pid_t, uint64_t) =
				Block_copy(s->pop_prepare);
			prep(s->own, (uint64_t)s->win);
			Block_release(prep);
		}
		return;
	}
	RETV(t == 5 && !s->act &&
	     !MSG(UL, CLS("NSEvent"), "pressedMouseButtons"));
	if ((t == 1 || t == 3 || t == 25) && s->pop_prepare) {
		void (^prep)(pid_t, uint64_t) = Block_copy(s->pop_prepare);
		prep(s->own, (uint64_t)s->win);
		Block_release(prep);
	}
	m = t < 64 ? 1ULL << t : 0;
	IF(m & 0x0a0000caULL, s->act = 1);
	IF(t == 9, s->act = 0);
	if (t == 22) {
		int p = MB(ev, "hasPreciseScrollingDeltas");
		dy = MD(ev, p ? "scrollingDeltaY" : "deltaY"),
		dx = MD(ev, p ? "scrollingDeltaX" : "deltaX");
	} else if (m & 0x600001eULL)
		cl = ML(ev, "clickCount"), btn = ML(ev, "buttonNumber");
	else if (m & 0x80000c0ULL)
		btn = ML(ev, "buttonNumber");
	else if (m & 0x1c00ULL)
		kc = MSG(unsigned short, ev, "keyCode");
	if (t == 10 || t == 11) {
		id d = mak4_ns_utf8(MID(ev, "characters"));
		const unsigned char *b =
			d ? MSG(const unsigned char *, d, "bytes") : 0;
		n = mak4_length(d), n = n > 64 ? 64 : n;
		REP(i, n) snprintf(hex + i * 2, 3, "%02x", b[i]);
	}
	snprintf(arg, sizeof(arg),
	         "%ld %lu %.3f %.3f %.6f %.3f %.3f %ld %ld %lu %u %s", s->win,
	         t, pt.x, pt.y, MD(ev, "timestamp"), dy, dx, cl, btn,
	         MSG(UL, ev, "modifierFlags"), kc, hex);
	if (t == 8 || t == 9) {
		CFStringRef sa = CFStringCreateWithCString(
				    0, arg, kCFStringEncodingUTF8),
			    pn = !s->scmd && s->port ?
			                 CFStringCreateCopy(
						 0, (CFStringRef)s->port) :
			                 0;
		mak4_wbox w = s->scmd && s->wk ? RT(s->wk) : 0;
		if (sa && (w || pn))
			dispatch_async(w ? MQ : ax_menu_q(), ^{
			  id u = w ? mak4_wbox_load(w) : 0;
			  if (w)
				  IF(u, (rvsend(u, "remote-input", (id)sa),
					 CF(u))),
					  CF(w);
			  else
				  mak4_remote_command((id)pn, "remote-input",
					              (id)sa),
					  CF(pn);
			  CF(sa);
			});
		else
			REL(sa), REL(w), REL(pn);
		return;
	}
	rvsend(o, "remote-input", STR(arg));
}
FN(static void, rv_clear_applet, (id o, struct rvd *s),
   tray_cell_free(s->cell), s->cell = 0, tray_expander_clear(LR(o));)
FN(static void, rv_b1, (id o, SEL c, BOOL v), struct rvd *s = RV(o);
   int bot = !v; IF(((void)c, s->bot != bot),
                    (s->bot = bot, IF(s->ap &&mak4_eqs(s->ap, "controlcenter"),
                                      rv_v(o, S("drawApplet")))));)
static void
rv_id1(id o, SEL c, id v)
{
	struct rvd *s = RV(o);
	id l;
	if (Q("setPort:"))
		C(&s->port, v);
	else if (Q("setAppletColor:"))
		A(&s->col, v);
	else if (Q("setStatusCommand:") || Q("setPopupEdge:") ||
	         Q("setPopupSpacing:") || Q("setPopupPrepare:") ||
	         Q("setPopupOpen:"))
		mak4_assign_block(
			Q("setStatusCommand:") ? (void *)&s->scmd :
			Q("setPopupEdge:")     ? (void *)&s->edge :
			Q("setPopupSpacing:")  ? (void *)&s->spacing :
			Q("setPopupPrepare:")  ? (void *)&s->pop_prepare :
						 (void *)&s->pop_open,
			v);
	else if (Q("setPixels:")) {
		double sc = s->sc > 0 ? s->sc : 1, wsc;
		CGRect b;
		RETV(s->px == v);
		A(&s->px, v), rv_clear_applet(o, s);
		IF(v, SB(o, "setWantsLayer:", YES));
		if (v && (wsc = win_scale(o)) > 0 &&
		    (s->sc <= 0 ||
		     (!mak4_empty_rect(b = mak4_bounds(o)) &&
		      IOSurfaceGetWidth((IOSurfaceRef)v) ==
		              (size_t)ceil(b.size.width * wsc) &&
		      IOSurfaceGetHeight((IOSurfaceRef)v) ==
		              (size_t)ceil(b.size.height * wsc))))
			sc = wsc;
		IF((l = LR(o)), (set_layer_img(l, v, kCAGravityCenter, sc),
		                 SB(l, "setMasksToBounds:", YES)));
	} else if (Q("selectInputSource:"))
		TISSelectInputSource((TISRef)MID(v, "representedObject"));
	else {
		if (s->ap && (Q("mouseEntered:") || Q("mouseExited:"))) {
			s->hov = Q("mouseEntered:"), IF(!s->hov, s->act = 0),
			rv_v(o, S("drawApplet"));
			RETV(!s->rst);
		}
		mak4_try_log("remote forward", ^{
		  rvfwd(o, v);
		});
	}
}
static void
rvcfg(id o, SEL c, id it, id px)
{
	struct rvd *s = RV(o);
	mak4_wbox w = s->wk;
	int had = TK(s);
	id v, ap, l;
	double sc = mak4_double(G(it, "scale"));
	(void)c, s->own = (v = G(it, "pid")) ? MSG(int, v, "intValue") : 0;
	s->win = mak4_int(G(it, "window")), C(&s->port, OSTR(G(it, "port")));
	IF(s->sc != sc && ((s->sc = sc), s->px && !s->ap && (l = LR(o))),
	   SF(l, "setContentsScale:", sc > 0 ? sc : 1));
	s->rst = mak4_flag(G(it, "raster")),
	s->itr = mak4_flag(G(it, "interactive"));
	if (had != TK(s)) {
		MV(o, "updateTrackingAreas");
		MV1(o, "setTrayPress:", BOOL(^)(void),
		    TK(s) ?
		            ^BOOL {
			      return rvax(w, 0);
			    } :
		            0);
		MV1(o, "setTrayControlRequest:", BOOL(^)(id),
		    TK(s) ?
		            ^BOOL(id idn) {
			      return rvax(w, idn);
			    } :
		            0);
	}
	if ((ap = mak4_panel_tray_applet(it),
	     s->ap != ap && !mak4_eq(s->ap, ap)))
		C(&s->ap, ap), rv_clear_applet(o, s),
			IF(!s->px && (l = LR(o)), S1(l, "setContents:", 0));
	C(&s->ic, s->ap && (!tray_applets_known(mak4_cstr(s->ap)) ||
	                    mak4_eqs(s->ap, "controlcenter")) ?
	                  OSTR(G(it, "icon")) :
	                  0);
	C(&s->lb, s->ic ? OSTR(G(it, "label")) : 0);
	rv_id1(o, S("setPixels:"), s->rst && !s->ap ? px : 0);
	mak4_tray_accessibility_metadata(o, it);
}
FN(static Class, iax, (void *st, uintptr_t a),
   static const struct mak4_method_spec
           ms[] = { E(vinit, "initWithFrame:"), E(vhit, "hitTest:"),
                    E(ryes1, "acceptsFirstMouse:"), E(axsz, "setFrameSize:"),
                    E(vbool, "B@:|isOpaque wantsUpdateLayer "
                             "isAccessibilityElement showsOwner"),
                    E(ax_v, "v@:|dealloc viewDidChangeBackingProperties "
                            "updateTrackingAreas "
                            "updateLayer cancelMenu finishMenuWork clear"),
                    E(ax_id1,
                      "v@:@|mouseEntered: mouseExited: mouseDown: setFont: "
                      "setForeground: setHighlightedText: setPanelAssets: "
                      "showItems:"),
                    E(ax_id1, "v@:@?|setPopupPrepare:"), E(rvgo, "i@:|owner"),
                    E(rvso, "v@:i|setOwner:"), E(vget, "@@:|foreground"),
                    E(axgf, "d@:|contentLeft menuEnd"),
                    E(axsl, "v@:d|setContentLeft:"),
                    E(ax_own,
                      "v@:@@qqd|showOwnerTitles:port:window:open:offset:") };
   return (void)st, (void)a,
          dcls(3, "NSView", "MAK4AXMenuView", sizeof(struct axd), ms,
               sizeof(ms) / sizeof(*ms));)
FN(static Class, irv, (void *st, uintptr_t a),
   static const struct mak4_method_spec ms
           [] = { E(vinit, "initWithFrame:"), E(vhit, "hitTest:"),
                  E(ryes1, "acceptsFirstMouse:"),
                  E(vbool,
                    "B@:|isOpaque wantsUpdateLayer acceptsFirstResponder "
                    "raster interactive hasAppletLayer"),
                  E(rv_v,
                    "v@:|dealloc updateLayer updateTrackingAreas drawApplet"),
                  E(rvgo, "i@:|owner"), E(rvso, "v@:i|setOwner:"),
                  E(rvgw, "q@:|sourceWindow"),
                  E(rvsw, "v@:q|setSourceWindow:"),
                  E(rv_b1, "v@:B|setTopEdge:"),
                  E(vget, "@@:|port pixels applet"),
                  E(vget, "@?@:|statusCommand popupEdge popupSpacing "
                          "popupPrepare popupOpen"),
                  E(rv_id1, "v@:@?|setStatusCommand: setPopupEdge: "
                            "setPopupSpacing: setPopupPrepare: "
                            "setPopupOpen:"),
                  E(rv_id1, "v@:@|setPort: setPixels: setAppletColor: "
                            "selectInputSource: "
                            "mouseEntered: mouseExited: mouseDown: mouseUp: "
                            "mouseDragged: "
                            "mouseMoved: rightMouseDown: rightMouseUp: "
                            "rightMouseDragged: "
                            "otherMouseDown: otherMouseUp: otherMouseDragged: "
                            "scrollWheel: "
                            "keyDown: keyUp: flagsChanged:"),
                  E(rvsh, "r*@:|appletShown"),
                  E(rvcfg, "v@:@@|configureTrayItem:pixels:") };
   Class p;
   return (void)st, (void)a,
          cls[4]    ? cls[4] :
          (p = SUP) ? dcls(4, class_getName(p), "MAK4RemoteSurfaceView",
                           sizeof(struct rvd), ms, 16) :
                      0;)
FN(Class, mak4_ax_menu_view_class, (void), return iax(0, 0);)
FN(Class, mak4_remote_surface_view_class, (void), return irv(0, 0);)
MAK4_CLASS_STUB(mak4_ax_menu_view_stub, "MAK4AXMenuView", iax);
MAK4_CLASS_STUB(mak4_remote_surface_view_stub, "MAK4RemoteSurfaceView", irv);
