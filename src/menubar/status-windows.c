#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <mach/mach.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#include "../objc-hook.h"
#include "../objc.h"
#include "arm64-match.h"
#include "popup-place.h"
#include "remote.h"
#include "status-windows.h"

#define EX "com.apple.menuextra."
#define S(x) sel_registerName(x)
#define C(x) objc_getClass(x)
#define K(o, c) mak4_kind((o), (c))
#define A(p, v) mak4_assign((p), (v))
#define G(d, k) mak4_get((d), k)
#define P(d, k, v) mak4_put((d), k, (v))
#define IS(w, c) ((c) && (w) && MSG1(BOOL, (w), "isKindOfClass:", Class, (c)))
#define DWIN(w) IS((w), C("MenuBarCore.DisplayItemAppKitWindow"))
#define CH(s) mak4_remote_channel(s)
enum {
	H_FRM,
	H_ANM,
	H_ORD,
	H_FNT,
	H_TRM,
	H_CNT
};

struct _malloc_zone_t;
extern id NSApp;
extern size_t malloc_size(const void *);
extern size_t malloc_zone_pressure_relief(struct _malloc_zone_t *, size_t);
extern id NSStringFromRect(CGRect);
extern CGRect NSRectFromString(id);
struct bcls {
	const char *nm;
	int ag;
	Class t;
	struct mak4_addhook h[H_CNT];
};
struct srec {
	int pid;
	char ap[48], sc[96], au[64];
	struct mak4_banner_slot s;
};
typedef void __attribute__((swiftcall)) (*mfn)(
	void *, void *, void *, void *, void *,
	void *__attribute__((swift_context)));

static const char *const sch = "org.mak4.panel.banner-slots";
static const char *const rch = "org.mak4.panel.banner-slots-request";
static char sck, agk;
static id rscenes, awins, pjson, oslots, oreq, swins;
static int agret, scret, ioout, agrest, agtk, b_act, rgrd, plc;
static unsigned long b_plc;
static const char *b_st = "off";
static mak4_banner_local_fn lfn;
static mak4_banner_walk_fn wfn;
static void (*sc_cb)(void);
static struct mak4_hook ordh, fnth, agh, nch;
static IMP nc_orig;
static dispatch_source_t agtm;
static id (*aglnc)(void);
static CFStringRef agnf;
static mach_port_t (*agmp)(void);
static kern_return_t (*agrg)(mach_port_t, int, void **,
                             mach_msg_type_number_t *);
static struct srec *slots;
static size_t nsl, csl;

id
mak4_obj_getter(id o, const char *s)
{
	SEL sl = S(s);
	Method m = o ? class_getInstanceMethod(object_getClass(o), sl) : NULL;
	return m && !strcmp(method_getTypeEncoding(m), "@16@0:8") ?
	               ((id (*)(id, SEL))objc_msgSend)(o, sl) :
	               0;
}

static const char *
u8(id v)
{
	return K(v, "NSString") && mak4_length(v) ? mak4_utf8(v) : NULL;
}

int
mak4_addhook_set(struct mak4_addhook *h, Class t, const char *sel,
                 const char *enc, IMP imp)
{
	SEL s = S(sel);
	Method own, inh;
	if (h->hooked)
		return 1;
	if (!t || (h->type && h->type != t))
		return 0;
	own = class_getInstanceMethod(t, s);
	inh = class_getInstanceMethod(class_getSuperclass(t), s);
	if (!own || strcmp(method_getTypeEncoding(own), enc))
		return 0;
	h->type = t;
	if (own == inh) {
		if (!class_addMethod(t, s, imp, enc))
			return 0;
		h->added = 1;
	} else {
		h->orig = method_setImplementation(own, imp);
	}
	return h->hooked = 1;
}

IMP
mak4_addhook_next(const struct mak4_addhook *h, SEL s)
{
	return h->orig ? h->orig :
	                 class_getMethodImplementation(
				 class_getSuperclass(h->type), s);
}

void
mak4_addhook_rm(struct mak4_addhook *h, const char *sel, IMP ours, int fin)
{
	SEL s = S(sel);
	Method m;
	if (!h->hooked || !(m = class_getInstanceMethod(h->type, s)) ||
	    method_getImplementation(m) != ours)
		return;
	if (h->added) {
		if (!fin)
			return;
		method_setImplementation(
			m, class_getMethodImplementation(
				   class_getSuperclass(h->type), s));
		h->hooked = h->added = 0;
	} else {
		method_setImplementation(m, h->orig), h->hooked = 0;
	}
}

static void
sdrop(int pid)
{
	size_t i, w = 0;
	if (pid == -2) {
		free(slots), slots = NULL, nsl = csl = 0;
		return;
	}
	for (i = 0; i < nsl; i++)
		if (slots[i].pid != pid)
			slots[w++] = slots[i];
	nsl = w;
}

static void
spush(int pid, const char *ap, const char *sc, const char *au,
      const struct mak4_banner_slot *s)
{
	struct srec *r;
	if (nsl == csl) {
		size_t nc = csl ? csl * 2 : 16;
		if (!(r = realloc(slots, nc * sizeof(*slots))))
			return;
		slots = r, csl = nc;
	}
	r = &slots[nsl++], memset(r, 0, sizeof(*r)), r->pid = pid, r->s = *s;
	if (ap)
		strlcpy(r->ap, ap, sizeof(r->ap));
	if (sc)
		strlcpy(r->sc, sc, sizeof(r->sc));
	if (au)
		strlcpy(r->au, au, sizeof(r->au));
}

static int
fslot(const char *ap, const char *sc, const char *au,
      struct mak4_banner_slot *out)
{
	int p;
	size_t i;
	for (p = 0; p < 2; p++)
		for (i = 0; i < nsl; i++)
			if ((slots[i].pid != 0) == p &&
			    ((ap && *ap && *slots[i].ap &&
			      !strcasecmp(slots[i].ap, ap)) ||
			     (sc && *sc && *slots[i].sc &&
			      !strcasecmp(slots[i].sc, sc)) ||
			     (au && *au && *slots[i].au &&
			      !strcasecmp(slots[i].au, au))))
				return *out = slots[i].s, 1;
	return 0;
}

static const char *
bident(id w, int full)
{
	const char *ax = u8(mak4_obj_getter(w, "accessibilityIdentifier"));
	const char *iv = u8(mak4_obj_getter(w, "identifier")), *s;
	id it;
	if (ax && strcasestr(ax, "system-banner"))
		return ax;
	if (iv && strcasestr(iv, "system-banner"))
		return iv;
	if ((s = ax ? ax : iv) || !full)
		return s;
	it = mak4_ivar_obj(mak4_ivar_obj(w, "controller"), "statusItem");
	s = u8(mak4_ivar_obj(it, "_sceneIdentifier"));
	return s ? s : u8(mak4_obj_getter(it, "autosaveName"));
}

static int
is_agban(id w)
{
	const char *s = w ? bident(w, 0) : NULL;
	return w && ((s && strcasestr(s, "system-banner")) ||
	             ML(w, "level") >= 101);
}

static int
rslot(id w, struct mak4_banner_slot *out)
{
	static const struct {
		const char *k1, *k2, *a0, *s0, *u0, *a1, *s1, *u1;
	} mp[7] = {
		{ "volume", "sound", "sound", EX "sound", "Sound", 0, 0, 0 },
		{ "display", 0, "display", EX "display", "Display", 0, 0, 0 },
		{ "keyboard-brightness", "backlight", "keyboardbrightness",
		  EX "keyboard-brightness", "KeyboardBrightness", 0,
		  EX "keyboardbrightness", 0 },
		{ "battery", 0, "battery", EX "battery", "Battery", 0, 0, 0 },
		{ "listening-mode", "smart-routing", "sound", EX "sound",
		  "Sound", "bluetooth", EX "bluetooth", "Bluetooth" },
		{ "focus", 0, "focus", EX "focusmode", "FocusModes", 0,
		  EX "focus", 0 },
		{ "accessory", "bluetooth", "bluetooth", EX "bluetooth",
		  "Bluetooth", "battery", EX "battery", "Battery" },
	};
	const char *idv;
	size_t i;
	if (lfn && lfn(w, out) && out->valid && out->w > 0 && out->h > 0)
		return 1;
	if ((idv = bident(w, 1)) && fslot(idv, idv, idv, out))
		return 1;
	for (i = 0; idv && i < 7; i++) {
		if (!strcasestr(idv, mp[i].k1) &&
		    !(mp[i].k2 && strcasestr(idv, mp[i].k2)))
			continue;
		if (fslot(mp[i].a0, mp[i].s0, mp[i].u0, out) ||
		    ((mp[i].a1 || mp[i].s1 || mp[i].u1) &&
		     fslot(mp[i].a1, mp[i].s1, mp[i].u1, out)))
			return 1;
		break;
	}
	return fslot("controlcenter", EX "controlcenter", "BentoBox", out);
}

static int
cframe(id w, const struct bcls *c, CGSize sz, CGRect *out)
{
	struct mak4_banner_slot sl = { 0 };
	struct PopupMargin m = { 0 };
	id ls, sc = 0, s;
	CGRect scr, sr;
	CGPoint pt;
	CGFloat ed;
	unsigned long i, n;
	if (!w || sz.width <= 0 || sz.height <= 0 || !rslot(w, &sl))
		return 0;
	if (c && c->ag && fabs(sz.width - 367) < 1 &&
	    fabs(sz.height - 151) < 1)
		m = (struct PopupMargin){ 9.5, 30.5, 75.5, 30.5 };
	sr = CGRectMake(sl.x, sl.y, sl.w, sl.h), ls = mak4_screens();
	for (i = 0, n = mak4_count(ls); i < n && !sc; i++)
		if (CGRectIntersectsRect(mak4_frame((s = mak4_at(ls, i))), sr))
			sc = s;
	if (!sc && !(sc = MID(w, "screen")) &&
	    !(sc = MC("NSScreen", "mainScreen")) && n)
		sc = mak4_at(ls, 0);
	if (!sc)
		return 0;
	scr = mak4_frame(sc);
	ed = !isnan(sl.edge) ? sl.edge :
	                       (CGRectGetMidY(sr) >= CGRectGetMidY(scr) ?
	                                CGRectGetMinY(sr) :
	                                CGRectGetMaxY(sr));
	pt = popup_place(sr, ed, scr, sz, m, sl.spacing);
	return *out = CGRectMake(pt.x, pt.y - sz.height, sz.width, sz.height),
	       1;
}

static void
evis(id w)
{
	long lv = ML(w, "level");
	unsigned long bh = MSG(unsigned long, w, "collectionBehavior");
	id rc;
	if (lv >= 101 && (bh & 0x53UL))
		return;
	if (!swins)
		swins = (id)CFRetain(mak4_weakmap());
	if (!(rc = MSG1(id, swins, "objectForKey:", id, w)))
		rc = mak4_dict(), mak4_set(swins, w, rc);
	if (lv < 101) {
		if (!G(rc, "level"))
			P(rc, "level", mak4_integer(lv));
		MV1(w, "setLevel:", long, 101L);
	}
	if (!(bh & 0x53UL)) {
		if (!G(rc, "behavior"))
			P(rc, "behavior", mak4_num_u(bh));
		MV1(w, "setCollectionBehavior:", unsigned long, bh | 2UL);
	}
}

static struct bcls bc[3] = {
	{ "ControlCenterApp.SystemBannerWindow", 0, Nil, { { 0 } } },
	{ "SystemBannerUI.SystemBannerWindow", 0, Nil, { { 0 } } },
	{ "MenuBarCore.DisplayItemAppKitWindow", 1, Nil, { { 0 } } },
};

static const struct bcls *
fbcls(id s)
{
	Class ex = object_getClass(s);
	size_t i;
	for (i = 0; i < 3; i++)
		if (bc[i].t && (bc[i].t == ex || IS(s, bc[i].t)))
			return &bc[i];
	return NULL;
}

static void
pord(id w, const struct bcls *c)
{
	CGRect cur = mak4_frame(w), pl;
	SEL s = S("setFrame:display:");
	if (cframe(w, c, cur.size, &pl) &&
	    (fabs(cur.origin.x - pl.origin.x) > .5 ||
	     fabs(cur.origin.y - pl.origin.y) > .5))
		++b_plc, ++plc,
			((void (*)(id, SEL, CGRect, BOOL))mak4_addhook_next(
				&c->h[H_FRM], s))(w, s, pl, NO),
			--plc;
	evis(w);
}

static void
anc(const struct bcls *c, id w, CGRect *f)
{
	CGRect pl;
	if (b_act && !plc && (!c->ag || is_agban(w)) &&
	    cframe(w, c, f->size, &pl))
		f->origin = pl.origin, ++b_plc, evis(w);
}

static void
h_frm(id s, SEL c, CGRect f, BOOL d)
{
	const struct bcls *b = fbcls(s);
	IMP nx = b ? mak4_addhook_next(&b->h[H_FRM], c) : NULL;
	if (b)
		anc(b, s, &f);
	if (nx)
		++plc, ((void (*)(id, SEL, CGRect, BOOL))nx)(s, c, f, d),
			--plc;
}

static void
h_anm(id s, SEL c, CGRect f, BOOL d, BOOL a)
{
	const struct bcls *b = fbcls(s);
	IMP nx = b ? mak4_addhook_next(&b->h[H_ANM], c) : NULL;
	if (b)
		anc(b, s, &f);
	if (nx)
		++plc,
			((void (*)(id, SEL, CGRect, BOOL, BOOL))nx)(s, c, f, d,
			                                            a),
			--plc;
}

static void
h_ord(id s, SEL c, long p, long o)
{
	const struct bcls *b = fbcls(s);
	IMP nx = b ? mak4_addhook_next(&b->h[H_ORD], c) : NULL;
	if (!nx)
		return;
	if (b_act && (!b->ag || is_agban(s))) {
		if (b->ag && !p && rgrd)
			return;
		if (p)
			pord(s, b);
		if (b->ag && ordh.method)
			nx = ordh.original;
	}
	((void (*)(id, SEL, long, long))nx)(s, c, p, o);
}

static void
h_fnt(id s, SEL c)
{
	const struct bcls *b = fbcls(s);
	IMP nx = b ? mak4_addhook_next(&b->h[H_FNT], c) : NULL;
	if (!nx)
		return;
	if (b_act && is_agban(s)) {
		pord(s, b);
		if (fnth.method)
			nx = fnth.original;
	}
	((void (*)(id, SEL))nx)(s, c);
}

static void
h_trm(id s, SEL c)
{
	const struct bcls *b = fbcls(s);
	IMP nx;
	if (!(b_act && rgrd && is_agban(s)) && b &&
	    (nx = mak4_addhook_next(&b->h[H_TRM], c)))
		((void (*)(id, SEL))nx)(s, c);
}

static const struct {
	const char *s, *e;
	IMP f;
	int ag;
} bsp[H_CNT] = {
	{ "setFrame:display:", "v52@0:8{CGRect={CGPoint=dd}{CGSize=dd}}16B48",
	  (IMP)h_frm, 0 },
	{ "setFrame:display:animate:",
	  "v56@0:8{CGRect={CGPoint=dd}{CGSize=dd}}16B48B52", (IMP)h_anm, 0 },
	{ "orderWindow:relativeTo:", "v32@0:8q16q24", (IMP)h_ord, 0 },
	{ "orderFrontRegardless", "v16@0:8", (IMP)h_fnt, 1 },
	{ "_termWindowIfOwner", "v16@0:8", (IMP)h_trm, 1 },
};

static void
eslot(const char *ap, const char *sc, const char *au,
      const struct mak4_banner_slot *s, void *ctx)
{
	id d;
	if (!s || !s->valid || s->w <= 0 || s->h <= 0)
		return;
	spush(0, ap, sc, au, s), d = mak4_dict();
	if (ap && *ap)
		P(d, "applet", STR(ap));
	if (sc && *sc)
		P(d, "scene", STR(sc));
	if (au && *au)
		P(d, "autosave", STR(au));
	P(d, "frame", NSStringFromRect(CGRectMake(s->x, s->y, s->w, s->h)));
	if (!isnan(s->edge))
		P(d, "edge", mak4_number(s->edge));
	P(d, "spacing", mak4_number(s->spacing)), mak4_add((id)ctx, d);
}

static void
bcast(id arr, int force)
{
	id bd = mak4_dict(), msg;
	P(bd, "pid", mak4_integer(getpid()));
	P(bd, "slots", arr ? arr : mak4_arr());
	if (!(msg = mak4_remote_encode(bd)))
		return;
	if (!force &&
	    ((pjson && mak4_eq(pjson, msg)) || (!pjson && !mak4_count(arr))))
		return;
	A(&pjson, msg), mak4_dnc_post(CH(sch), msg, 0);
}

static void
aprem(id note)
{
	id obj, dec, arr, pv, d, fs, ed, sp;
	int pid = -1;
	unsigned long i, n;
	CGRect f;
	if (!b_act || !u8((obj = MID(note, "object"))))
		return;
	dec = mak4_remote_decode(obj);
	if (K(dec, "NSArray")) {
		arr = dec;
	} else if (K(dec, "NSDictionary") &&
	           K((arr = G(dec, "slots")), "NSArray")) {
		if (K((pv = G(dec, "pid")), "NSNumber")) {
			if ((pid = MSG(int, pv, "intValue")) == getpid())
				return;
			if (pid <= 0)
				pid = -1;
		}
	} else {
		return;
	}
	sdrop(pid);
	for (i = 0, n = mak4_count(arr); i < n; i++) {
		struct mak4_banner_slot s;
		d = mak4_at(arr, i);
		if (!K(d, "NSDictionary") || !u8((fs = G(d, "frame"))))
			continue;
		f = NSRectFromString(fs);
		if (f.size.width <= 0 || f.size.height <= 0)
			continue;
		ed = G(d, "edge"), sp = G(d, "spacing");
		s = (struct mak4_banner_slot){
			f.origin.x,
			f.origin.y,
			f.size.width,
			f.size.height,
			K(ed, "NSNumber") ? mak4_double(ed) : NAN,
			K(sp, "NSNumber") ? mak4_double(sp) : 0,
			1
		};
		spush(pid, u8(G(d, "applet")), u8(G(d, "scene")),
		      u8(G(d, "autosave")), &s);
	}
}

void
mak4_status_banner_install(mak4_banner_local_fn ll, mak4_banner_walk_fn ws)
{
	Class w = C("NSWindow"), t;
	size_t i, k;
	int any = 0;
	id q = MC("NSOperationQueue", "mainQueue");
	lfn = ll, wfn = ws, b_plc = 0;
	for (i = 0; i < 3; i++) {
		if (!(t = C(bc[i].nm)) || !w ||
		    !MSG1(BOOL, (id)t, "isSubclassOfClass:", Class, w))
			continue;
		bc[i].t = t;
		for (k = 0; k < H_CNT; k++)
			if (!bsp[k].ag || bc[i].ag)
				any |= mak4_addhook_set(&bc[i].h[k], t,
				                        bsp[k].s, bsp[k].e,
				                        bsp[k].f);
	}
	b_act = 1, b_st = any ? "on" : "unavailable";
	if (!oslots)
		A(&oslots, mak4_addobs(mak4_dnc(), CH(sch), 0, q, ^(id n) {
		  aprem(n);
		}));
	if (!oreq)
		A(&oreq, mak4_addobs(mak4_dnc(), CH(rch), 0, q, ^(id n) {
		  size_t j;
		  (void)n;
		  for (j = 0; b_act && pjson && j < nsl; j++)
			  if (!slots[j].pid) {
				  mak4_dnc_post(CH(sch), pjson, 0);
				  break;
			  }
		}));
	if (bc[2].h[H_ORD].hooked)
		mak4_dnc_post(CH(rch), 0, 0);
}

void
mak4_status_banner_uninstall(int fin)
{
	id *ob[2] = { &oslots, &oreq }, ks, w, rc, v;
	size_t i, k;
	unsigned long j, n;
	b_act = rgrd = plc = 0, b_st = "off", lfn = NULL, wfn = NULL;
	if (swins) {
		ks = MID(MID(swins, "keyEnumerator"), "allObjects");
		for (j = 0, n = mak4_count(ks); j < n; j++) {
			w = mak4_at(ks, j);
			if (!(rc = MSG1(id, swins, "objectForKey:", id, w)))
				continue;
			if ((v = G(rc, "level")))
				MV1(w, "setLevel:", long, ML(v, "longValue"));
			if ((v = G(rc, "behavior")))
				MV1(w, "setCollectionBehavior:", unsigned long,
				    MSG(unsigned long, v,
				        "unsignedLongValue"));
		}
		A(&swins, 0);
	}
	for (i = 0; i < 2; i++)
		if (*ob[i])
			MV1(mak4_dnc(), "removeObserver:", id, *ob[i]),
				A(ob[i], 0);
	sdrop(-2), A(&pjson, 0);
	for (i = 0; i < 3; i++)
		for (k = 0; k < H_CNT; k++)
			if (!bsp[k].ag || bc[i].ag)
				mak4_addhook_rm(&bc[i].h[k], bsp[k].s,
				                bsp[k].f, fin);
}

void
mak4_status_banner_retire_guard(int a)
{
	rgrd = a != 0;
}
const char *
mak4_status_banner_state(void)
{
	return b_st;
}
unsigned long
mak4_status_banner_placements(void)
{
	return b_plc;
}

void
mak4_status_banner_publish_slots(void)
{
	id nx;
	if (b_act && wfn)
		sdrop(0), nx = mak4_arr(), wfn(eslot, nx), bcast(nx, 0);
}

void
mak4_status_banner_clear_slots(void)
{
	sdrop(0);
	if (pjson)
		bcast(mak4_arr(), 1), A(&pjson, 0);
}

int
mak4_status_banner_ready(void)
{
	size_t i, k;
	if (b_act || rgrd || plc || oslots || oreq || nsl || pjson || swins)
		return 0;
	for (i = 0; i < 3; i++)
		for (k = 0; k < H_CNT; k++)
			if (bc[i].h[k].hooked)
				return 0;
	return 1;
}

int
mak4_status_scene_builtin(const char *s)
{
	return s && !strncmp(s, EX, sizeof(EX) - 1);
}

const char *
mak4_status_scene_applet(const char *idv)
{
	static const char *const tb[7][2] = {
		{ "battery", "battery" },
		{ "bluetooth", "bluetooth" },
		{ "controlcenter", "controlcenter" },
		{ "keyboard", "keyboard" },
		{ "now-playing", "nowplaying" },
		{ "sound", "sound" },
		{ "wifi", "wifi" },
	};
	size_t i;
	if (!mak4_status_scene_builtin(idv))
		return NULL;
	for (i = 0; i < 7; i++)
		if (!strcmp(tb[i][0], idv + sizeof(EX) - 1))
			return tb[i][1];
	return NULL;
}

int
mak4_status_scene_window(void *w)
{
	Class t = C("AppKit.NSHostedViewSceneWindow"), ak = C("NSWindow");
	const char *im = t ? class_getImageName(t) : NULL;
	const char *ai = ak ? class_getImageName(ak) : NULL;
	return im && ai && !strcmp(im, ai) && IS((id)w, t);
}

static id
scit(id v, unsigned d)
{
	id ks, c;
	unsigned long i, n;
	if (!v)
		return nil;
	if (mak4_eqs(mak4_obj_getter(v, "accessibilityRole"),
	             "AXMenuBarItem") &&
	    mak4_method(object_getClass(v), "accessibilityPerformPress",
	                "B16@0:8", 0))
		return v;
	if (!d ||
	    !K((ks = mak4_obj_getter(v, "accessibilityChildren")), "NSArray"))
		return nil;
	for (i = 0, n = mak4_count(ks); i < n; i++)
		if ((c = scit(mak4_at(ks, i), d - 1)))
			return c;
	return nil;
}

void *
mak4_status_scene_item(void *v)
{
	return scit(v, 3);
}

static unsigned long
cdwins(void)
{
	id ws = NSApp && C("MenuBarCore.DisplayItemAppKitWindow") ?
	                MID(NSApp, "windows") :
	                0;
	unsigned long i, n = mak4_count(ws), c = 0;
	for (i = 0; i < n; i++)
		c += DWIN(mak4_at(ws, i));
	return c;
}

static unsigned long
cdwins_dead(void)
{
	id ws = NSApp && C("MenuBarCore.DisplayItemAppKitWindow") ?
	                MID(NSApp, "windows") :
	                0;
	unsigned long i, n = mak4_count(ws), c = 0;
	for (i = 0; i < n; i++) {
		id w = mak4_at(ws, i);
		c += DWIN(w) && ML(w, "windowNumber") <= 0;
	}
	return c;
}

static id
eag(id w, int wd, int rl)
{
	id st = w ? mak4_assoc(w, &agk) : nil;
	if (st)
		return st;
	st = mak4_dict(), P(st, "wanted", mak4_boolean(wd));
	P(st, "released", mak4_boolean(rl)), P(st, "termed", mak4_boolean(0));
	mak4_setassoc(w, &agk, st);
	if (!awins)
		awins = (id)CFRetain(mak4_weakset());
	return mak4_add(awins, w), st;
}

static void
ragw(id w)
{
	id st;
	if (!DWIN(w))
		return;
	if (!(st = mak4_assoc(w, &agk)))
		st = eag(w, MB(w, "isVisible"), MB(w, "isReleasedWhenClosed")),
		MV1(w, "setReleasedWhenClosed:", BOOL, NO);
	if (ML(w, "windowNumber") > 0) {
		++ioout, MV1(w, "orderOut:", id, nil), --ioout;
		if (mak4_method(object_getClass(w), "_termWindowIfOwner",
		                "v16@0:8", 0))
			MV(w, "_termWindowIfOwner"),
				P(st, "termed", mak4_boolean(1));
	}
}

static id
sckey(id w, id *vo)
{
	id v = MID(w, "contentView"), tg = mak4_status_scene_item(v);
	id k = mak4_obj_getter(tg, "accessibilityIdentifier");
	if (vo)
		*vo = v;
	return K(k, "NSString") && mak4_length(k) ? k : nil;
}

static int
scready(id v, id k)
{
	CGSize sz;
	if (!mak4_status_scene_builtin(mak4_utf8(k))) {
		if (!v || !MID(v, "layer") || MB(v, "isHidden"))
			return 0;
		sz = mak4_bounds(v).size;
		if (!isfinite(sz.width) || !isfinite(sz.height) ||
		    sz.width <= 0 || sz.height <= 0)
			return 0;
	}
	return 1;
}

static int
trord(id s, int sh)
{
	id st = s ? mak4_assoc(s, &sck) : nil;
	if (st) {
		if (sh || !ioout)
			P(st, "wanted", mak4_boolean(sh));
		return sh;
	}
	if (sh && scret && mak4_status_scene_window(s)) {
		id v, k;
		if (mak4_winnum(s) <= 0 || !(k = sckey(s, &v)) ||
		    !scready(v, k))
			return 0;
		mak4_status_scene_retire_window(s);
		if ((st = mak4_assoc(s, &sck)))
			P(st, "wanted", mak4_boolean(1));
		if (sc_cb)
			sc_cb();
		return 1;
	}
	if (agret && DWIN(s)) {
		if (!(st = mak4_assoc(s, &agk)))
			eag(s, sh, MB(s, "isReleasedWhenClosed"));
		else if (sh || !ioout)
			P(st, "wanted", mak4_boolean(sh));
		return sh;
	}
	return 0;
}

static void
post_sc_ord(id s)
{
	id v, k, st;
	if (!scret || !mak4_status_scene_window(s) || mak4_assoc(s, &sck))
		return;
	if (mak4_winnum(s) > 0 && (k = sckey(s, &v)) && scready(v, k)) {
		mak4_status_scene_retire_window(s);
		if ((st = mak4_assoc(s, &sck)))
			P(st, "wanted", mak4_boolean(1));
	}
	if (sc_cb)
		sc_cb();
}

static void
sh_ord(id s, SEL c, long p, long o)
{
	if (!trord(s, p != 0) && ordh.original) {
		((void (*)(id, SEL, long, long))ordh.original)(s, c, p, o);
		if (p != 0)
			post_sc_ord(s);
	}
}
static void
sh_fnt(id s, SEL c)
{
	if (!trord(s, 1) && fnth.original) {
		((void (*)(id, SEL))fnth.original)(s, c);
		post_sc_ord(s);
	}
}
static id
sh_agi(id s, SEL c, CGRect f, unsigned long st, unsigned long bk, BOOL df)
{
	id w = agh.original ?
	               ((id (*)(id, SEL, CGRect, unsigned long, unsigned long,
	                        BOOL))agh.original)(s, c, f, st, bk, df) :
	               nil;
	if (agret && w)
		ragw(w);
	return w;
}

static void
ewh(void)
{
	mak4_hook_admit(&ordh, "NSWindow",
	                "orderWindow:relativeTo:", "v32@0:8q16q24", 0, 0,
	                (IMP)sh_ord);
	mak4_hook_admit(&fnth, "NSWindow", "orderFrontRegardless", "v16@0:8",
	                0, 0, (IMP)sh_fnt);
}

static void
uwh(void)
{
	if (!agret && !scret && (!rscenes || !mak4_count(rscenes)))
		mak4_hook_remove(&ordh), mak4_hook_remove(&fnth),
			A(&rscenes, 0);
}

void
mak4_status_scene_set_retire(int on, void (*cb)(void))
{
	scret = on != 0;
	sc_cb = scret ? cb : NULL;
	if (scret)
		ewh();
	else
		uwh();
}

int
mak4_status_scene_retired(void *w)
{
	return w && mak4_assoc((id)w, &sck) != nil;
}

void
mak4_status_scene_retire_window(void *win)
{
	id w = win, st;
	if (!w || !mak4_status_scene_window(w) || mak4_assoc(w, &sck))
		return;
	ewh(), st = mak4_dict(),
	       P(st, "wanted", mak4_boolean(MB(w, "isVisible")));
	mak4_setassoc(w, &sck, st);
	if (!rscenes)
		rscenes = (id)CFRetain(mak4_weakset());
	mak4_add(rscenes, w), ++ioout, MV1(w, "orderOut:", id, nil), --ioout;
}

void
mak4_status_scene_restore_window(void *win)
{
	id w = win, st = w ? mak4_assoc(w, &sck) : nil;
	int wd;
	if (!st)
		return;
	wd = mak4_flag(G(st, "wanted")), mak4_setassoc(w, &sck, nil);
	if (rscenes)
		MV1(rscenes, "removeObject:", id, w);
	if (wd)
		MV(w, "orderFrontRegardless");
	uwh();
}

void *
mak4_status_scene_representative(void *reps)
{
	id arr = reps, fb = nil, w;
	unsigned long i, n;
	if (!K(arr, "NSArray"))
		return nil;
	for (i = 0, n = mak4_count(arr); i < n; i++) {
		w = mak4_at(arr, i);
		if (mak4_visible(w) && mak4_winnum(w) > 0)
			return w;
		if (!fb && mak4_winnum(w) > 0)
			fb = w;
	}
	return fb ? fb : (n ? mak4_at(arr, 0) : nil);
}

static int
loc_agm(void **wco, void **swso, void **swto, void ***wto, mfn *fno,
        void **emp)
{
	id app = NSApp ? NSApp :
	                 (C("NSApplication") ?
	                          MC("NSApplication", "sharedApplication") :
	                          nil);
	id del = app ? MID(app, "delegate") : nil;
	Class cs[3] = { del ? object_getClass(del) : Nil,
	                C("_TtC11MenuBarCore19WorkspaceController"),
	                C("_TtC11MenuBarCore18SystemWindowServer") };
	ptrdiff_t wco_, eo, wo, mo, o;
	struct mak4_ivar_desc iv[4] = {
		{ 0, "workspaceController", NULL, 0, NULL, &wco_ },
		{ 1, "environment", NULL, 0, NULL, &eo },
		{ 1, "windowDisplayItemControllers", NULL, 0, NULL, &wo },
		{ 2, "metricsDelegate", NULL, 0, NULL, &mo },
	};
	void *wc, *sws = NULL, *swt = NULL, *p, *ea, **wt;
	mfn fn;
	if (!mak4_bind_ivars(cs, iv, 4) || wco_ < 0 || eo < 0 || wo <= eo ||
	    mo < 0)
		return 0;
	wc = *(void **)((char *)del + wco_);
	if (!wc || ((uintptr_t)wc & 7) || malloc_size(wc) < (size_t)wo)
		return 0;
	for (o = (eo + 7) & ~(ptrdiff_t)7; o + 16 <= wo; o += 8) {
		p = *(void **)((char *)wc + o);
		if (p && !((uintptr_t)p & 7) && malloc_size(p) >= 64 &&
		    malloc_size(p) >= (size_t)mo + 16 &&
		    ptrauth_strip(*(void **)p,
		                  ptrauth_key_process_independent_data) ==
		            (void *)cs[2]) {
			sws = p, swt = *(void **)((char *)wc + o + 8);
			break;
		}
	}
	if (!sws || !(ea = dlsym(RTLD_DEFAULT, "_swiftEmptyArrayStorage")))
		return 0;
	wt = *(void **)((char *)sws + mo + 8);
	if (!wt || ((uintptr_t)wt & 7) || !wt[1])
		return 0;
	if (!(fn = (mfn)ptrauth_auth_function(
		      wt[1], ptrauth_key_function_pointer,
		      ptrauth_blend_discriminator(&wt[1], 0xdc98))))
		return 0;
	return *wco = wc, *swso = sws, *swto = swt, *wto = wt, *fno = fn,
	       *emp = ea, 1;
}

static int
res_sky(void)
{
	static const char path[] = "/System/Library/PrivateFrameworks/"
				   "SkyLight.framework/SkyLight";
	void *sky, *act;
	id (*lnc)(void);
	CFStringRef *ns, nn;
	const uint32_t *ins;
	mach_port_t (*mp)(void) = NULL;
	kern_return_t (*ra)(mach_port_t, int, void **,
	                    mach_msg_type_number_t *) = NULL;
	size_t i;
	if (aglnc && agnf && agmp && agrg)
		return 1;
	if (!(sky = dlopen(path, RTLD_NOLOAD)) &&
	    !(sky = dlopen(path, RTLD_NOW)))
		return 0;
	lnc = (id (*)(void))dlsym(sky,
	                          "SLSCoordinatedLocalNotificationCenter");
	ns = (CFStringRef *)dlsym(
		sky, "kSLSCoordinatedMenuBarAgentUpdateNotificationName");
	nn = ns && *ns ? *ns :
	                 CFSTR("kSLSCoordinatedMenuBarAgentUpdateNotificationN"
	                       "ame");
	act = dlsym(sky, "$s8SkyLight22SLSMenuBarAgentManagerC8activate_"
	                 "012providesMenuD6ImagesyAC8Delegate_p_SbtF");
	if (!lnc || !nn || !act)
		return 0;
	ins = ptrauth_strip(act, ptrauth_key_function_pointer);
	for (i = 0; i + 4 < 40; i++)
		if ((ins[i] & 0xfc000000u) == 0x94000000u &&
		    (ins[i + 1] & 0xfffffc1fu) == 0x12000001u &&
		    (ins[i + 4] & 0xfc000000u) == 0x94000000u) {
			mp = ptrauth_sign_unauthenticated(
				(void *)mak4_arm64_branch_target(&ins[i]),
				ptrauth_key_function_pointer, 0);
			ra = ptrauth_sign_unauthenticated(
				(void *)mak4_arm64_branch_target(&ins[i + 4]),
				ptrauth_key_function_pointer, 0);
			break;
		}
	if (!mp || !ra)
		return 0;
	return aglnc = lnc, agnf = nn, agmp = mp, agrg = ra, 1;
}

static void
cagtm(void)
{
	if (agtm)
		dispatch_source_cancel(agtm), dispatch_release(agtm),
			agtm = NULL;
	__atomic_store_n(&agrest, 0, __ATOMIC_RELEASE);
	agtk = 0;
	mak4_hook_remove(&nch);
}

static void
ag_tick(void *ctx)
{
	mach_port_t pt;
	void *raw = NULL, *pl;
	mach_msg_type_number_t len = 0;
	id d, nc, inf;
	(void)ctx;
	if (!__atomic_load_n(&agrest, __ATOMIC_ACQUIRE)) {
		cagtm();
		return;
	}
	if (cdwins() > 0 && ++agtk < 20)
		return;
	cagtm();
	if (!agmp || !agrg || !aglnc || !agnf || !MACH_PORT_VALID(pt = agmp()))
		return;
	if (agrg(pt, 1, &raw, &len) != KERN_SUCCESS || !raw || !len) {
		if (raw && len)
			vm_deallocate(mach_task_self(), (vm_address_t)raw,
			              len);
		return;
	}
	pl = objc_autoreleasePoolPush();
	d = MSG2(id, CLS("NSData"), "dataWithBytes:length:", const void *, raw,
	         unsigned long, len);
	vm_deallocate(mach_task_self(), (vm_address_t)raw, len);
	if (d && (nc = aglnc()) &&
	    (inf = MSG2(id, CLS("NSDictionary"),
	                "dictionaryWithObject:forKey:", id, d, id,
	                STR("update"))))
		MSG3(void, nc, "postNotificationName:object:userInfo:", id,
		     (id)agnf, id, nil, id, inf);
	objc_autoreleasePoolPop(pl);
}

static void
ag_post(id s, SEL c, id nm, id obj, id inf)
{
	IMP orig;
	if (__atomic_load_n(&agrest, __ATOMIC_ACQUIRE) && aglnc &&
	    s == aglnc() && agnf && mak4_eq(nm, (id)agnf))
		return;
	orig = __atomic_load_n(&nc_orig, __ATOMIC_ACQUIRE);
	if (!orig)
		orig = nch.original;
	if (orig)
		((void (*)(id, SEL, id, id, id))orig)(s, c, nm, obj, inf);
}

void
mak4_status_agent_retire(void)
{
	id ws;
	unsigned long i, n;
	cagtm();
	if (!C("MenuBarCore.DisplayItemAppKitWindow"))
		return;
	ewh();
	mak4_hook_admit(&agh, "MenuBarCore.DisplayItemAppKitWindow",
	                "initWithContentRect:styleMask:backing:defer:",
	                "@68@0:8{CGRect={CGPoint=dd}{CGSize=dd}}16Q48Q56B64",
	                0, 0, (IMP)sh_agi);
	agret = 1, ws = MID(NSApp, "windows");
	for (i = 0, n = mak4_count(ws); i < n; i++)
		ragw(mak4_at(ws, i));
	malloc_zone_pressure_relief(NULL, 0);
}

void
mak4_status_agent_restore(void)
{
	id all, w, st;
	int had = awins != nil || agret,
	    was = __atomic_load_n(&agrest, __ATOMIC_ACQUIRE), need;
	void *wc, *sws, *swt, *ea, **wt;
	mfn fn;
	dispatch_source_t t;
	unsigned long i, n;
	agret = 0, cagtm(), mak4_hook_remove(&agh);
	if (awins) {
		all = MID(awins, "allObjects");
		for (i = 0, n = mak4_count(all); i < n; i++) {
			int rl;
			w = mak4_at(all, i), st = mak4_assoc(w, &agk);
			rl = mak4_flag(G(st, "released"));
			mak4_setassoc(w, &agk, nil);
			MV1(w, "setReleasedWhenClosed:", BOOL, rl ? YES : NO);
		}
		A(&awins, 0);
	}
	uwh();
	need = had || cdwins_dead() > 0;
	if (!C("MenuBarCore.DisplayItemAppKitWindow") ||
	    (!need && !was && cdwins() > 0))
		return;
	if (!res_sky())
		return;
	if (need && loc_agm(&wc, &sws, &swt, &wt, &fn, &ea)) {
		if (mak4_hook_admit(&nch, "NSNotificationCenter",
		                    "postNotificationName:object:userInfo:",
		                    "v40@0:8@16@24@32", 0, 0, (IMP)ag_post)) {
			__atomic_store_n(&nc_orig, nch.original,
			                 __ATOMIC_RELEASE);
			__atomic_store_n(&agrest, 1, __ATOMIC_RELEASE);
		}
		fn(sws, swt, ea, (void *)object_getClass((id)wc), wt, wc);
	}
	if ((t = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0,
	                                dispatch_get_main_queue()))) {
		agtm = t, agtk = 0;
		__atomic_store_n(&agrest, 1, __ATOMIC_RELEASE);
		dispatch_source_set_timer(
			t,
			dispatch_time(DISPATCH_TIME_NOW, 25 * NSEC_PER_MSEC),
			25 * NSEC_PER_MSEC, 5 * NSEC_PER_MSEC);
		dispatch_source_set_event_handler_f(t, ag_tick);
		dispatch_resume(t);
	} else {
		cagtm();
	}
}

int
mak4_status_agent_ready(void)
{
	return !agret && !scret &&
	       !__atomic_load_n(&agrest, __ATOMIC_ACQUIRE) && !awins &&
	       !agh.method && !nch.method && !rscenes && !ordh.method &&
	       !fnth.method;
}

void *
mak4_status_scene_windows(int *unres)
{
	id scs = mak4_dict(), ws = MID(NSApp, "windows"), w, v, k, g;
	unsigned long i, n = mak4_count(ws);
	if (unres)
		*unres = 0;
	for (i = 0; i < n; i++) {
		if (!mak4_status_scene_window((w = mak4_at(ws, i))))
			continue;
		if (!(k = sckey(w, &v))) {
			if (v && unres)
				*unres = 1;
			continue;
		}
		if (!mak4_status_scene_retired(w)) {
			if (mak4_winnum(w) <= 0) {
				if (unres)
					*unres = 1;
				continue;
			}
			if (!scready(v, k))
				continue;
		}
		if (!(g = MSG1(id, scs, "objectForKey:", id, k)))
			g = mak4_arr(), mak4_set(scs, k, g);
		mak4_add(g, w);
	}
	return scs;
}

int
mak4_status_scene_press(void *v, int sec)
{
	id t = mak4_status_scene_item(v);
	const char *a = sec ? "accessibilityPerformShowMenu" :
	                      "accessibilityPerformPress";
	return mak4_method(object_getClass(t), a, "B16@0:8", 0) && MB(t, a);
}
