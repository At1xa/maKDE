#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <mach-o/getsect.h>
#include <mach/mach.h>
#include <mach/vm_purgable.h>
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
#include "code-page.h"
#include "popup-place.h"
#include "remote.h"
#include "status-windows.h"

#define EX "com.apple.menuextra."
#define AG_CLS "MenuBarCore.DisplayItemAppKitWindow"
#define IS(w, c) ((c) && (w) && MSG1(BOOL, (w), "isKindOfClass:", Class, (c)))
#define ALGN(p) ((p) && !((uintptr_t)(p) & 7))
#define SKY_PATH \
        "/System/Library/PrivateFrameworks/SkyLight.framework/SkyLight"
#define DROPOBS(c, p)                                   \
        (*(p) ? (MV1((c), "removeObserver:", id, *(p)), \
                 mak4_assign(((p)), 0)) :               \
                (void)0)
#define SKY_DROP(w)                                                           \
        (__atomic_load_n(&agret, __ATOMIC_ACQUIRE) && (int32_t)(w) <= 0 ?     \
                 (__atomic_add_fetch(&ag_sky_hits, 1, __ATOMIC_RELAXED), 1) : \
                 0)
#define DRECT "{CGRect={CGPoint=dd}{CGSize=dd}}"
#define H_FRM 0
#define H_ANM 1
#define H_ORD 2
#define H_FNT 3
#define H_TRM 4
#define H_CNT 5
#define W_ORD 0
#define W_FNT 1
#define W_CNT 2

struct _malloc_zone_t;
extern id NSApp, NSWindowWillCloseNotification;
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
	char k[3][96];
	struct mak4_banner_slot s;
};
typedef void __attribute__((swiftcall)) (*mfn)(
	void *, void *, void *, void *, void *,
	void *__attribute__((swift_context)));

static const char *const sch = "org.mak4.panel.banner-slots";
static const char *const rch = "org.mak4.panel.banner-slots-request";
static const char *const skeys[3] = { "applet", "scene", "autosave" };
static char sck, agk;
static id rscenes, awins, pjson, oslots, oreq, swins, agobs;
static int agret, scret, ioout, agrest, b_act, rgrd, plc, cmpfull;
static unsigned long b_plc, ag_sky_hits, cmpgen;
static const char *b_st = "off";
static mak4_banner_local_fn lfn;
static mak4_banner_walk_fn wfn;
static void (*sc_cb)(void);
static struct mak4_hook wh[W_CNT], agh, nch;
static IMP nc_orig;
static dispatch_source_t agtm, cmptm;
static struct {
	uint32_t *stub, saved[4];
	void *orig;
	int patched;
} ag_st[3];
static void **ag_obs_slot, *ag_obs_orig;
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
	SEL sl = sel_registerName(s);
	Method m = o ? class_getInstanceMethod(object_getClass(o), sl) : NULL;
	return m && !strcmp(method_getTypeEncoding(m), "@16@0:8") ?
	               ((id (*)(id, SEL))objc_msgSend)(o, sl) :
	               0;
}
static const char *
u8(id v)
{
	return mak4_kind(v, "NSString") && mak4_length(v) ? mak4_utf8(v) :
	                                                    NULL;
}
static id
ensure_weak(id *slot, int map)
{
	if (!*slot)
		*slot = (id)CFRetain(map ? mak4_weakmap() : mak4_weakset());
	return *slot;
}
static void
arm_tm(dispatch_source_t *tp, uint64_t ms, void (*fn)(void *), void *ctx)
{
	int fresh = !*tp;
	if (fresh &&
	    !(*tp = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0,
	                                   dispatch_get_main_queue())))
		return;
	if (fresh)
		dispatch_source_set_event_handler_f(*tp, fn);
	dispatch_set_context(*tp, ctx);
	dispatch_source_set_timer(
		*tp, dispatch_time(DISPATCH_TIME_NOW, ms * NSEC_PER_MSEC),
		DISPATCH_TIME_FOREVER,
		(uint64_t)(ms < 50 ? ms / 5 : 50) * NSEC_PER_MSEC);
	if (fresh)
		dispatch_resume(*tp);
}
int
mak4_addhook_set(struct mak4_addhook *h, Class t, const char *sel,
                 const char *enc, IMP imp)
{
	SEL s = sel_registerName(sel);
	Method own;
	if (h->hooked)
		return 1;
	if (!t || (h->type && h->type != t) ||
	    !(own = class_getInstanceMethod(t, s)) ||
	    strcmp(method_getTypeEncoding(own), enc))
		return 0;
	h->type = t;
	if (own == class_getInstanceMethod(class_getSuperclass(t), s)) {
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
	SEL s = sel_registerName(sel);
	Method m;
	if (!h->hooked || !(m = class_getInstanceMethod(h->type, s)) ||
	    method_getImplementation(m) != ours || (h->added && !fin))
		return;
	method_setImplementation(
		m, h->added ? class_getMethodImplementation(
				      class_getSuperclass(h->type), s) :
			      h->orig);
	h->hooked = h->added = 0;
}
void
mak4_status_compact_cancel(void)
{
	++cmpgen;
	cmpfull = 0;
	mak4_cancel_source(&cmptm);
}
static void
cmp_run(void *ctx)
{
	static void (*sim_warn)(uint64_t), (*ca_blk)(void), (*ca_col)(int);
	static int res_done;
	int full = cmpfull, st = 0;
	void *pl;
	if ((unsigned long)(uintptr_t)ctx != cmpgen)
		return;
	mak4_status_compact_cancel();
	pl = objc_autoreleasePoolPush();
	MV(CLS("CATransaction"), "flush");
	if (!res_done) {
		sim_warn = dlsym(RTLD_DEFAULT,
		                 "cache_simulate_memory_warning_event");
		ca_blk = dlsym(RTLD_DEFAULT, "CABackingStoreCollectBlocking");
		if (!ca_blk)
			ca_blk = dlsym(RTLD_DEFAULT,
			               "_CABackingStoreCollectBlocking");
		ca_col = dlsym(RTLD_DEFAULT, "CARenderCollect");
		res_done = 1;
	}
	if (full) {
		if (sim_warn)
			sim_warn(8);
		if (NSApp &&
		    mak4_method(object_getClass(NSApp),
		                "_callMemoryPressureHandlers", "v16@0:8", 0))
			MV(NSApp, "_callMemoryPressureHandlers");
	}
	ca_blk ? ca_blk() : (ca_col ? ca_col(1) : (void)0);
	vm_purgable_control(mach_task_self(), 0, VM_PURGABLE_PURGE_ALL, &st);
	malloc_zone_pressure_relief(NULL, 0);
	objc_autoreleasePoolPop(pl);
}
void
mak4_status_compact_memory(int full)
{
	if (mak4_mainthread()) {
		cmpfull |= full != 0;
		arm_tm(&cmptm, cmpfull ? 3000 : 250, cmp_run,
		       (void *)(uintptr_t)(++cmpgen));
	}
}
static void
sdrop(int pid)
{
	size_t i, w = 0;
	if (pid == -2) {
		free(slots);
		slots = NULL;
		nsl = csl = 0;
		return;
	}
	for (i = 0; i < nsl; i++)
		if (slots[i].pid != pid)
			slots[w++] = slots[i];
	nsl = w;
}
static void
spush(int pid, const char *const ks[3], const struct mak4_banner_slot *s)
{
	struct srec *r;
	size_t i, nc;
	if (nsl == csl) {
		if (!(r = realloc(slots,
		                  (nc = csl ? csl * 2 : 16) * sizeof(*r))))
			return;
		slots = r;
		csl = nc;
	}
	r = &slots[nsl++];
	memset(r, 0, sizeof(*r));
	r->pid = pid;
	r->s = *s;
	for (i = 0; i < 3; i++)
		if (ks[i])
			strlcpy(r->k[i], ks[i], sizeof(r->k[i]));
}
static int
fslot(const char *const ks[3], struct mak4_banner_slot *out)
{
	int p;
	size_t i, j;
	for (p = 0; p < 2; p++)
		for (i = 0; i < nsl; i++)
			if ((slots[i].pid != 0) == p)
				for (j = 0; j < 3; j++)
					if (ks[j] && *ks[j] &&
					    *slots[i].k[j] &&
					    !strcasecmp(slots[i].k[j],
					                ks[j])) {
						*out = slots[i].s;
						return 1;
					}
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
	static const char *const mp[7][8] = {
		{ "volume", "sound", "sound", EX "sound", "Sound" },
		{ "display", 0, "display", EX "display", "Display" },
		{ "keyboard-brightness", "backlight", "keyboardbrightness",
		  EX "keyboard-brightness", "KeyboardBrightness", 0,
		  EX "keyboardbrightness" },
		{ "battery", 0, "battery", EX "battery", "Battery" },
		{ "listening-mode", "smart-routing", "sound", EX "sound",
		  "Sound", "bluetooth", EX "bluetooth", "Bluetooth" },
		{ "focus", 0, "focus", EX "focusmode", "FocusModes", 0,
		  EX "focus" },
		{ "accessory", "bluetooth", "bluetooth", EX "bluetooth",
		  "Bluetooth", "battery", EX "battery", "Battery" },
	};
	static const char *const cc[3] = { "controlcenter", EX "controlcenter",
	                                   "BentoBox" };
	const char *idv, *same[3];
	size_t i;
	if (lfn && lfn(w, out) && out->valid && out->w > 0 && out->h > 0)
		return 1;
	if ((idv = bident(w, 1))) {
		same[0] = same[1] = same[2] = idv;
		if (fslot(same, out))
			return 1;
		for (i = 0; i < 7; i++)
			if (strcasestr(idv, mp[i][0]) ||
			    (mp[i][1] && strcasestr(idv, mp[i][1])))
				return fslot(&mp[i][2], out) ||
				       fslot(&mp[i][5], out) || fslot(cc, out);
	}
	return fslot(cc, out);
}
static int
cframe(id w, const struct bcls *c, CGSize sz, CGRect *out)
{
	struct mak4_banner_slot sl = { 0 };
	struct PopupMargin m = { 0 };
	id sc, ls;
	CGRect scr, sr;
	CGPoint pt;
	if (!w || sz.width <= 0 || sz.height <= 0 || !rslot(w, &sl))
		return 0;
	if (c && c->ag && fabs(sz.width - 367) < 1 &&
	    fabs(sz.height - 151) < 1)
		m = (struct PopupMargin){ 9.5, 30.5, 75.5, 30.5 };
	sr = CGRectMake(sl.x, sl.y, sl.w, sl.h);
	if (!(sc = mak4_screen_for_rect(sr)) && !(sc = MID(w, "screen")) &&
	    !(sc = MC("NSScreen", "mainScreen")) &&
	    mak4_count((ls = mak4_screens())))
		sc = mak4_at(ls, 0);
	if (!sc)
		return 0;
	scr = mak4_frame(sc);
	pt = popup_place(sr, sl.edge, scr, sz, m, sl.spacing);
	*out = CGRectMake(pt.x, pt.y - sz.height, sz.width, sz.height);
	return 1;
}
static void
evis(id w)
{
	long lv = ML(w, "level");
	unsigned long bh = MSG(unsigned long, w, "collectionBehavior");
	id rc;
	if (lv >= 101 && (bh & 0x53UL))
		return;
	if (!(rc = MSG1(id, ensure_weak(&swins, 1), "objectForKey:", id, w))) {
		rc = mak4_dict();
		mak4_set(swins, w, rc);
	}
	if (lv < 101)
		(mak4_get(rc, "level") ?
		         (void)0 :
		         mak4_put(rc, "level", mak4_integer(lv))),
			MV1(w, "setLevel:", long, 101L);
	if (!(bh & 0x53UL))
		(mak4_get(rc, "behavior") ?
		         (void)0 :
		         mak4_put(rc, "behavior", mak4_num_u(bh))),
			MV1(w, "setCollectionBehavior:", unsigned long,
			    bh | 2UL);
}
static struct bcls bc[3] = {
	{ "ControlCenterApp.SystemBannerWindow", 0, Nil, { { 0 } } },
	{ "SystemBannerUI.SystemBannerWindow", 0, Nil, { { 0 } } },
	{ AG_CLS, 1, Nil, { { 0 } } },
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
h_setfrm(id s, SEL c, int hi, CGRect f, BOOL d, BOOL a, int has_a)
{
	const struct bcls *b = fbcls(s);
	IMP nx = b ? mak4_addhook_next(&b->h[hi], c) : NULL;
	CGRect pl;
	if (b && b_act && !plc && (!b->ag || is_agban(s)) &&
	    cframe(s, b, f.size, &pl)) {
		f.origin = pl.origin;
		++b_plc;
		evis(s);
	}
	if (b && b->ag && agret && !is_agban(s) && ML(s, "windowNumber") <= 0)
		d = a = NO;
	if (!nx)
		return;
	++plc;
	has_a ? ((void (*)(id, SEL, CGRect, BOOL, BOOL))nx)(s, c, f, d, a) :
		((void (*)(id, SEL, CGRect, BOOL))nx)(s, c, f, d);
	--plc;
}
static void
h_frm(id s, SEL c, CGRect f, BOOL d)
{
	h_setfrm(s, c, H_FRM, f, d, NO, 0);
}
static void
h_anm(id s, SEL c, CGRect f, BOOL d, BOOL a)
{
	h_setfrm(s, c, H_ANM, f, d, a, 1);
}
static void
h_ord_do(id s, SEL c, int is_ord, long p, long o)
{
	const struct bcls *b = fbcls(s);
	IMP nx =
		b ? mak4_addhook_next(&b->h[is_ord ? H_ORD : H_FNT], c) : NULL;
	int wi = is_ord ? W_ORD : W_FNT;
	if (!nx)
		return;
	if (b_act && (is_ord ? (!b->ag || is_agban(s)) : is_agban(s))) {
		if (is_ord && b->ag && !p && rgrd)
			return;
		if (!is_ord || p) {
			CGRect cur = mak4_frame(s), pl;
			SEL fs = sel_registerName("setFrame:display:");
			if (cframe(s, b, cur.size, &pl) &&
			    (fabs(cur.origin.x - pl.origin.x) > .5 ||
			     fabs(cur.origin.y - pl.origin.y) > .5)) {
				++b_plc;
				++plc;
				((void (*)(id, SEL, CGRect, BOOL))
				         mak4_addhook_next(&b->h[H_FRM], fs))(
					s, fs, pl, NO);
				--plc;
			}
			evis(s);
		}
		if (b->ag && wh[wi].method)
			nx = wh[wi].original;
	}
	is_ord ? ((void (*)(id, SEL, long, long))nx)(s, c, p, o) :
		 ((void (*)(id, SEL))nx)(s, c);
}
static void
h_ord(id s, SEL c, long p, long o)
{
	h_ord_do(s, c, 1, p, o);
}
static void
h_fnt(id s, SEL c)
{
	h_ord_do(s, c, 0, 0, 0);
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
	{ "setFrame:display:", "v52@0:8" DRECT "16B48", (IMP)h_frm, 0 },
	{ "setFrame:display:animate:", "v56@0:8" DRECT "16B48B52", (IMP)h_anm,
	  0 },
	{ "orderWindow:relativeTo:", "v32@0:8q16q24", (IMP)h_ord, 0 },
	{ "orderFrontRegardless", "v16@0:8", (IMP)h_fnt, 1 },
	{ "_termWindowIfOwner", "v16@0:8", (IMP)h_trm, 1 },
};
static void
eslot(const char *ap, const char *sc, const char *au,
      const struct mak4_banner_slot *s, void *ctx)
{
	const char *ks[3] = { ap, sc, au };
	id d;
	size_t i;
	if (!s || !s->valid || s->w <= 0 || s->h <= 0)
		return;
	spush(0, ks, s);
	d = mak4_dict();
	for (i = 0; i < 3; i++)
		if (ks[i] && *ks[i])
			mak4_set(d, STR(skeys[i]), STR(ks[i]));
	mak4_put(d, "frame",
	         NSStringFromRect(CGRectMake(s->x, s->y, s->w, s->h)));
	if (!isnan(s->edge))
		mak4_put(d, "edge", mak4_number(s->edge));
	mak4_put(d, "spacing", mak4_number(s->spacing));
	mak4_add((id)ctx, d);
}
static void
bcast(id arr, int force)
{
	id bd = mak4_dict(), msg;
	mak4_put(bd, "pid", mak4_integer(getpid()));
	mak4_put(bd, "slots", (arr ? arr : mak4_arr()));
	if (!(msg = mak4_remote_encode(bd)) ||
	    (!force &&
	     ((pjson && mak4_eq(pjson, msg)) || (!pjson && !mak4_count(arr)))))
		return;
	mak4_assign((&pjson), msg);
	mak4_dnc_post(mak4_remote_channel(sch), msg, 0);
}
static void
aprem(id note)
{
	id obj = MID(note, "object"), dec, arr, pv, d, fs, ed, sp;
	int pid = -1;
	unsigned long i, n;
	size_t j;
	if (!b_act || !u8(obj))
		return;
	dec = mak4_remote_decode(obj);
	if (mak4_kind(dec, "NSArray"))
		arr = dec;
	else if (mak4_kind(dec, "NSDictionary") &&
	         mak4_kind(((arr = mak4_get(dec, "slots"))), "NSArray")) {
		if (mak4_kind(((pv = mak4_get(dec, "pid"))), "NSNumber") &&
		    (pid = MSG(int, pv, "intValue")) == getpid())
			return;
		pid = pid > 0 ? pid : -1;
	} else
		return;
	sdrop(pid);
	for (i = 0, n = mak4_count(arr); i < n; i++) {
		const char *ks[3];
		CGRect f;
		struct mak4_banner_slot s;
		if (!mak4_kind(((d = mak4_at(arr, i))), "NSDictionary") ||
		    !u8((fs = mak4_get(d, "frame"))) ||
		    mak4_empty_rect((f = NSRectFromString(fs))))
			continue;
		ed = mak4_get(d, "edge");
		sp = mak4_get(d, "spacing");
		s = (struct mak4_banner_slot){
			f.origin.x,
			f.origin.y,
			f.size.width,
			f.size.height,
			mak4_kind(ed, "NSNumber") ? mak4_double(ed) : NAN,
			mak4_kind(sp, "NSNumber") ? mak4_double(sp) : 0,
			1
		};
		for (j = 0; j < 3; j++)
			ks[j] = u8(mak4_get_string(d, skeys[j]));
		spush(pid, ks, &s);
	}
}
static int
bhooks_op(int mode, int fin)
{
	Class w = objc_getClass("NSWindow"), t;
	size_t i, k;
	int r = mode == 0;
	for (i = 0; i < 3; i++) {
		if (mode == 1 &&
		    (!(t = objc_getClass(bc[i].nm)) || !w ||
		     !MSG1(BOOL, (id)t, "isSubclassOfClass:", Class, w)))
			continue;
		if (mode == 1)
			bc[i].t = t;
		for (k = 0; k < H_CNT; k++) {
			if (bsp[k].ag && !bc[i].ag)
				continue;
			if (mode == 0 && bc[i].h[k].hooked)
				return 0;
			if (mode == 1)
				r |= mak4_addhook_set(&bc[i].h[k], t, bsp[k].s,
				                      bsp[k].e, bsp[k].f);
			else if (mode == 2)
				mak4_addhook_rm(&bc[i].h[k], bsp[k].s,
				                bsp[k].f, fin);
		}
	}
	return r;
}
void
mak4_status_banner_install(mak4_banner_local_fn ll, mak4_banner_walk_fn ws)
{
	id q = MC("NSOperationQueue", "mainQueue");
	lfn = ll;
	wfn = ws;
	b_plc = 0;
	b_act = 1;
	b_st = bhooks_op(1, 0) ? "on" : "unavailable";
	if (!oslots)
		mak4_assign((&oslots),
		            mak4_addobs(mak4_dnc(), mak4_remote_channel(sch),
		                        0, q, ^(id n) {
					  aprem(n);
					}));
	if (!oreq)
		mak4_assign(
			(&oreq),
			mak4_addobs(
				mak4_dnc(), mak4_remote_channel(rch), 0, q,
				^(id n) {
				  size_t j;
				  (void)n;
				  for (j = 0; b_act && pjson && j < nsl; j++)
					  if (!slots[j].pid)
						  return mak4_dnc_post(
							  mak4_remote_channel(
								  sch),
							  pjson, 0);
				}));
	if (bc[2].h[H_ORD].hooked)
		mak4_dnc_post(mak4_remote_channel(rch), 0, 0);
}
void
mak4_status_banner_uninstall(int fin)
{
	id ks, w, rc, v;
	unsigned long j, n;
	b_act = rgrd = plc = 0;
	b_st = "off";
	lfn = NULL;
	wfn = NULL;
	for (ks = MID(MID(swins, "keyEnumerator"), "allObjects"), j = 0,
	    n = mak4_count(ks);
	     j < n; j++) {
		if (!(rc = MSG1(id, swins, "objectForKey:", id,
		                ((w = mak4_at(ks, j))))))
			continue;
		if ((v = mak4_get(rc, "level")))
			MV1(w, "setLevel:", long, ML(v, "longValue"));
		if ((v = mak4_get(rc, "behavior")))
			MV1(w, "setCollectionBehavior:", unsigned long,
			    MSG(unsigned long, v, "unsignedLongValue"));
	}
	mak4_assign((&swins), 0);
	DROPOBS(mak4_dnc(), &oslots);
	DROPOBS(mak4_dnc(), &oreq);
	sdrop(-2);
	mak4_assign((&pjson), 0);
	bhooks_op(2, fin);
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
	if (b_act && wfn) {
		sdrop(0);
		nx = mak4_arr();
		wfn(eslot, nx);
		bcast(nx, 0);
	}
}
void
mak4_status_banner_clear_slots(void)
{
	sdrop(0);
	if (pjson) {
		bcast(mak4_arr(), 1);
		mak4_assign((&pjson), 0);
	}
}
int
mak4_status_banner_ready(void)
{
	return !b_act && !rgrd && !plc && !oslots && !oreq && !nsl && !pjson &&
	       !swins && bhooks_op(0, 0);
}
int
mak4_status_scene_builtin(const char *s)
{
	return s && !strncmp(s, EX, sizeof(EX) - 1);
}
const char *
mak4_status_scene_applet(const char *idv)
{
	static const char *const tb[7] = { "battery",       "bluetooth",
	                                   "controlcenter", "keyboard",
	                                   "now-playing",   "sound",
	                                   "wifi" };
	size_t i;
	if (!mak4_status_scene_builtin(idv))
		return NULL;
	for (i = 0; i < 7; i++)
		if (!strcmp(tb[i], idv + sizeof(EX) - 1))
			return i == 4 ? "nowplaying" : tb[i];
	return NULL;
}
int
mak4_status_scene_window(void *w)
{
	Class t = objc_getClass("AppKit.NSHostedViewSceneWindow"),
	      ak = objc_getClass("NSWindow");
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
	    !mak4_kind(((ks = mak4_obj_getter(v, "accessibilityChildren"))),
	               "NSArray"))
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
cdwins_ex(int dead_only, id skip)
{
	id ws = NSApp && objc_getClass(AG_CLS) ? MID(NSApp, "windows") : 0;
	unsigned long i, n = mak4_count(ws), c = 0;
	for (i = 0; i < n; i++) {
		id w = mak4_at(ws, i);
		if (w != skip)
			c += IS(w, objc_getClass(AG_CLS)) &&
			     (!dead_only || ML(w, "windowNumber") <= 0);
	}
	return c;
}
#define cdwins(dead_only) cdwins_ex((dead_only), nil)
static void
ag_qlayer(id l, id ly, Class bdc, int dep)
{
	id ss;
	unsigned long i, n;
	if (!l || dep > 16)
		return;
	if (bdc && IS(l, bdc)) {
		if (!MSG1(id, ly, "objectForKey:", id, l))
			mak4_set(ly, l,
			         mak4_integer(
					 (MB(l, "isEnabled") ? 1 : 0) |
					 (mak4_responds(l, "tracksLuma") ?
					          2 | (MB(l, "tracksLuma") ?
					                       4 :
					                       0) :
					          0)));
		MV1(l, "setEnabled:", BOOL, NO);
		if (mak4_responds(l, "setTracksLuma:"))
			MV1(l, "setTracksLuma:", BOOL, NO);
	}
	for (ss = MID(l, "sublayers"), i = 0, n = mak4_count(ss); i < n; i++)
		ag_qlayer(mak4_at(ss, i), ly, bdc, dep + 1);
}
static int
ag_qview(id v, id hv, id ly, Class bdc, int is_root, int hide, int dep)
{
	id ss;
	const char *cn;
	unsigned long i, n;
	int has_sc;
	if (!v)
		return 0;
	ag_qlayer(MID(v, "layer"), ly, bdc, 0);
	cn = object_getClassName(v);
	has_sc = cn && (strstr(cn, "Scene") || strstr(cn, "Hosted"));
	if (dep < 16)
		for (ss = MID(v, "subviews"), i = 0, n = mak4_count(ss); i < n;
		     i++)
			has_sc |= ag_qview(mak4_at(ss, i), hv, ly, bdc, 0,
			                   hide, dep + 1);
	if (hide && !is_root && !has_sc && !MB(v, "isHidden")) {
		mak4_add(hv, v);
		MV1(v, "setHidden:", BOOL, YES);
	}
	return has_sc;
}
static void
ag_qwin(id w, id st, int hide)
{
	id cv, hv = nil, ly;
	if (!w || !st || (hide && is_agban(w)) ||
	    !(cv = MID(w, "contentView")))
		return;
	if (hide && !(hv = mak4_get(st, "hidden"))) {
		hv = mak4_weakset();
		mak4_put(st, "hidden", hv);
	}
	if (!(ly = mak4_get(st, "layers"))) {
		ly = mak4_weakmap();
		mak4_put(st, "layers", ly);
	}
	ag_qview(cv, hv, ly, objc_getClass("CABackdropLayer"), 1, hide, 0);
}
static void
ag_rwin(id st)
{
	id ly = st ? mak4_get(st, "layers") : nil, ks, l, rec, v;
	unsigned long i, n;
	for (ks = MID(MID(ly, "keyEnumerator"), "allObjects"), i = 0,
	    n = mak4_count(ks);
	     i < n; i++)
		if ((rec = MSG1(id, ly, "objectForKey:", id,
		                ((l = mak4_at(ks, i)))))) {
			long fl = mak4_int(rec);
			MV1(l, "setEnabled:", BOOL, (fl & 1) != 0);
			if ((fl & 2) && mak4_responds(l, "setTracksLuma:"))
				MV1(l, "setTracksLuma:", BOOL, (fl & 4) != 0);
		}
	for (ks = MID((st ? mak4_get(st, "hidden") : nil), "allObjects"),
	    i = 0, n = mak4_count(ks);
	     i < n; i++)
		if ((v = mak4_at(ks, i)))
			MV1(v, "setHidden:", BOOL, NO);
}
static id
eag(id w, int wd, int rl)
{
	id st = w ? mak4_assoc(w, &agk) : nil;
	if (st)
		return st;
	st = mak4_dict();
	mak4_put(st, "wanted", mak4_boolean(wd));
	mak4_put(st, "released", mak4_boolean(rl));
	mak4_put(st, "termed", mak4_boolean(0));
	mak4_setassoc(w, &agk, st);
	mak4_add(ensure_weak(&awins, 0), w);
	return st;
}
static void
ragw(id w)
{
	id st;
	if (!IS(w, objc_getClass(AG_CLS)))
		return;
	if (!(st = mak4_assoc(w, &agk))) {
		st = eag(w, MB(w, "isVisible"), MB(w, "isReleasedWhenClosed"));
		MV1(w, "setReleasedWhenClosed:", BOOL, NO);
	}
	ag_qwin(w, st, 1);
	if (ML(w, "windowNumber") > 0) {
		++ioout;
		MV1(w, "orderOut:", id, nil);
		--ioout;
		if (mak4_method(object_getClass(w), "_termWindowIfOwner",
		                "v16@0:8", 0)) {
			MV(CLS("CATransaction"), "flush");
			MV(w, "_termWindowIfOwner");
			mak4_put(st, "termed", mak4_boolean(1));
		}
	}
}
static id
sckey(id w, id *vo)
{
	id v = MID(w, "contentView"), tg = mak4_status_scene_item(v);
	id k = mak4_obj_getter(tg, "accessibilityIdentifier");
	if (vo)
		*vo = v;
	return mak4_kind(k, "NSString") && mak4_length(k) ? k : nil;
}
static int
scready(id v, id k)
{
	CGSize sz;
	if (mak4_status_scene_builtin(mak4_utf8(k)))
		return 1;
	if (!v || !MID(v, "layer") || MB(v, "isHidden"))
		return 0;
	sz = mak4_bounds(v).size;
	return isfinite(sz.width) && isfinite(sz.height) && sz.width > 0 &&
	       sz.height > 0;
}
static int
try_retire_sc(id s)
{
	id v, k, st;
	if (!(k = sckey(s, &v)) || !scready(v, k))
		return 0;
	mak4_status_scene_retire_window(s);
	if ((st = mak4_assoc(s, &sck)))
		mak4_put(st, "wanted", mak4_boolean(1));
	return 1;
}
static int
trord(id s, int sh)
{
	id st = s ? mak4_assoc(s, &sck) : nil;
	if (st)
		return (sh || !ioout) ?
		               (mak4_put(st, "wanted", mak4_boolean(sh)), sh) :
		               sh;
	if (sh && scret && mak4_status_scene_window(s))
		return try_retire_sc(s) ? (sc_cb ? (sc_cb(), 1) : 1) : 0;
	if (agret && IS(s, objc_getClass(AG_CLS))) {
		if (!(st = mak4_assoc(s, &agk)))
			st = eag(s, sh, MB(s, "isReleasedWhenClosed"));
		else if (sh || !ioout)
			mak4_put(st, "wanted", mak4_boolean(sh));
		if (sh)
			ag_qwin(s, st, 1);
		return sh;
	}
	return 0;
}
static void
sh_do(id s, SEL c, int is_ord, long p, long o)
{
	int sh = is_ord ? (p != 0) : 1;
	IMP orig = wh[is_ord ? W_ORD : W_FNT].original;
	if (trord(s, sh) || !orig)
		return;
	is_ord ? ((void (*)(id, SEL, long, long))orig)(s, c, p, o) :
		 ((void (*)(id, SEL))orig)(s, c);
	if (sh && scret && mak4_status_scene_window(s) &&
	    !mak4_assoc(s, &sck)) {
		try_retire_sc(s);
		if (sc_cb)
			sc_cb();
	}
}
static void
sh_ord(id s, SEL c, long p, long o)
{
	sh_do(s, c, 1, p, o);
}
static void
sh_fnt(id s, SEL c)
{
	sh_do(s, c, 0, 0, 0);
}
static id
sh_agi(id s, SEL c, CGRect f, unsigned long st, unsigned long bk, BOOL df)
{
	typedef id (*fn)(id, SEL, CGRect, unsigned long, unsigned long, BOOL);
	id w = agh.original ? ((fn)agh.original)(s, c, f, st, bk, df) : nil;
	if (agret && w)
		ragw(w);
	return w;
}
static void
ewh(void)
{
	static const struct mak4_hook_desc d[W_CNT] = {
		{ "NSWindow", "orderWindow:relativeTo:", "v32@0:8q16q24", 0, 0,
		  (IMP)sh_ord },
		{ "NSWindow", "orderFrontRegardless", "v16@0:8", 0, 0,
		  (IMP)sh_fnt },
	};
	mak4_hook_table_install(wh, d, W_CNT);
}
static void
uwh(void)
{
	if (!agret && !scret && (!rscenes || !mak4_count(rscenes))) {
		mak4_hook_table_remove(wh, W_CNT);
		mak4_assign((&rscenes), 0);
	}
}
void
mak4_status_scene_set_retire(int on, void (*cb)(void))
{
	scret = on != 0, sc_cb = scret ? cb : NULL, scret ? ewh() : uwh();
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
	int vis;
	if (!w || !mak4_status_scene_window(w) || mak4_assoc(w, &sck))
		return;
	vis = MB(w, "isVisible");
	ewh();
	st = mak4_dict();
	mak4_put(st, "wanted", mak4_boolean(vis));
	mak4_setassoc(w, &sck, st);
	mak4_add(ensure_weak(&rscenes, 0), w);
	if (vis) {
		++ioout;
		MV1(w, "orderOut:", id, nil);
		--ioout;
	}
	if (mak4_responds(w, "discardCachedImage"))
		MV(w, "discardCachedImage");
	ag_qwin(w, st, 0);
	mak4_status_compact_memory(1);
}
void
mak4_status_scene_restore_window(void *win)
{
	id w = win, st = w ? mak4_assoc(w, &sck) : nil;
	int wd;
	if (!st)
		return;
	wd = mak4_flag(mak4_get(st, "wanted"));
	ag_rwin(st);
	mak4_setassoc(w, &sck, nil);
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
	if (!mak4_kind(arr, "NSArray"))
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
static void *
main_sect(const char *seg, const char *sec, unsigned long *sz)
{
	const struct mach_header_64 *h =
		(const struct mach_header_64 *)_dyld_get_image_header(0);
	return h ? getsectiondata(h, seg, sec, sz) : NULL;
}
static int
loc_agm(void **wco, void **swso, void **swto, void ***wto, mfn *fno,
        void **emp)
{
	id app = NSApp ? NSApp :
	                 (objc_getClass("NSApplication") ?
	                          MC("NSApplication", "sharedApplication") :
	                          nil),
	   del = app ? MID(app, "delegate") : nil;
	Class cs[3] = {
		del ? object_getClass(del) : Nil,
		objc_getClass("_TtC11MenuBarCore19WorkspaceController"),
		objc_getClass("_TtC11MenuBarCore18SystemWindowServer")
	};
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
	    mo < 0 || !(wc = *(void **)((char *)del + wco_)) || !ALGN(wc) ||
	    malloc_size(wc) < (size_t)wo)
		return 0;
	for (o = (eo + 7) & ~(ptrdiff_t)7; o + 16 <= wo; o += 8) {
		p = *(void **)((char *)wc + o);
		if (ALGN(p) && malloc_size(p) >= 64 &&
		    malloc_size(p) >= (size_t)mo + 16 &&
		    ptrauth_strip((*(void **)p),
		                  ptrauth_key_process_independent_data) ==
		            (void *)cs[2]) {
			sws = p;
			swt = *(void **)((char *)wc + o + 8);
			break;
		}
	}
	if (!sws || !(ea = dlsym(RTLD_DEFAULT, "_swiftEmptyArrayStorage")) ||
	    !(wt = *(void **)((char *)sws + mo + 8)) || !ALGN(wt) || !wt[1] ||
	    !(fn = (mfn)ptrauth_auth_function(
		      wt[1], ptrauth_key_function_pointer,
		      ptrauth_blend_discriminator(&wt[1], 0xdc98))))
		return 0;
	*wco = wc;
	*swso = sws;
	*swto = swt;
	*wto = wt;
	*fno = fn;
	*emp = ea;
	return 1;
}
static int
res_sky(void)
{
	void *sky, *act;
	id (*lnc)(void);
	CFStringRef *ns, nn;
	const uint32_t *ins;
	size_t i;
	if (aglnc && agmp && agrg)
		return 1;
	if ((!(sky = dlopen(SKY_PATH, RTLD_NOLOAD)) &&
	     !(sky = dlopen(SKY_PATH, RTLD_NOW))) ||
	    !(lnc = dlsym(sky, "SLSCoordinatedLocalNotificationCenter")) ||
	    !(act = dlsym(sky, "$s8SkyLight22SLSMenuBarAgentManagerC8activate_"
	                       "012providesMenuD6ImagesyAC8Delegate_p_SbtF")))
		return 0;
	ns = dlsym(sky, "kSLSCoordinatedMenuBarAgentUpdateNotificationName");
	nn = ns && *ns ? *ns : NULL;
	for (ins = ptrauth_strip(act, ptrauth_key_function_pointer), i = 0;
	     i + 4 < 40; i++)
		if ((ins[i] & 0xfc000000u) == 0x94000000u &&
		    (ins[i + 1] & 0xfffffc1fu) == 0x12000001u &&
		    (ins[i + 4] & 0xfc000000u) == 0x94000000u) {
			agmp = ptrauth_sign_unauthenticated(
				(void *)mak4_arm64_branch_target(&ins[i]),
				ptrauth_key_function_pointer, 0);
			agrg = ptrauth_sign_unauthenticated(
				(void *)mak4_arm64_branch_target(&ins[i + 4]),
				ptrauth_key_function_pointer, 0);
			aglnc = lnc;
			agnf = nn;
			return 1;
		}
	return 0;
}
static int
ag_patch_stub(uint32_t *st, const uint32_t w[4])
{
	size_t off = 0, n, ps = vm_page_size;
	while (off < 4) {
		uint32_t *tgt = st + off;
		uintptr_t pg = (uintptr_t)tgt & ~(uintptr_t)(ps - 1);
		size_t rem = (ps - ((uintptr_t)tgt - pg)) / sizeof(*w);
		n = 4 - off < rem ? 4 - off : rem;
		if (mak4_code_page_patch(tgt, w + off, n, NULL))
			return -1;
		off += n;
	}
	return 0;
}
static uint32_t *
ag_find_stub(void *tgt)
{
	unsigned long gsz = 0, ssz = 0, i;
	void **got = (void **)main_sect("__DATA_CONST", "__auth_got", &gsz),
	     **slot = NULL, *want = ptrauth_strip(tgt, ptrauth_key_asia);
	uint32_t *sts;
	for (i = 0; got && !slot && i < gsz / 8; i++)
		if (ptrauth_strip(got[i], ptrauth_key_asia) == want)
			slot = &got[i];
	sts = slot ? (uint32_t *)main_sect("__TEXT", "__auth_stubs", &ssz) :
	             NULL;
	for (i = 0; sts && i + 4 <= ssz / 4; i += 4) {
		uint32_t *s = sts + i;
		if ((s[0] & 0x9f00001fu) == 0x90000011u &&
		    (s[1] & 0xffc003ffu) == 0x91000231u &&
		    s[2] == 0xf9400230u && s[3] == 0xd71f0a11u &&
		    mak4_arm64_adrp_add(s) == (uintptr_t)slot)
			return s;
	}
	return NULL;
}
static int32_t
h_slswp(CFTypeRef tx, uint32_t wid, CFStringRef k, CFTypeRef v)
{
	typedef int32_t (*fn)(CFTypeRef, uint32_t, CFStringRef, CFTypeRef);
	return SKY_DROP(wid) ? 0 : ((fn)ag_st[0].orig)(tx, wid, k, v);
}
static int32_t
h_slssp(CFTypeRef tx, uint32_t wid, uint64_t sp, CFArrayRef rm)
{
	typedef int32_t (*fn)(CFTypeRef, uint32_t, uint64_t, CFArrayRef);
	return SKY_DROP(wid) ? 0 : ((fn)ag_st[1].orig)(tx, wid, sp, rm);
}
static int32_t
h_cgstag(uint32_t cid, uint32_t wid, const uint32_t *tags, int sz)
{
	typedef int32_t (*fn)(uint32_t, uint32_t, const uint32_t *, int);
	return SKY_DROP(wid) ? 0 : ((fn)ag_st[2].orig)(cid, wid, tags, sz);
}
static void
h_slsobs(CFTypeRef tx, uint32_t wid, int trusted)
{
	if (!SKY_DROP(wid) && ag_obs_orig)
		((void (*)(CFTypeRef, uint32_t, int))ag_obs_orig)(tx, wid,
		                                                  trusted);
}
static void
ag_hook_sky(void)
{
	static const struct {
		const char *nm;
		const void *fn;
	} sk[3] = {
		{ "SLSTransactionSetWindowProperty", (const void *)h_slswp },
		{ "SLSTransactionAddWindowToSpaceAndRemoveFromSpaces",
		  (const void *)h_slssp },
		{ "CGSSetWindowTags", (const void *)h_cgstag },
	};
	static const char osym[] =
		"SLSTransactionSetWindowTrustedForObscuring";
	void *sky = dlopen(SKY_PATH, RTLD_NOLOAD), *orig;
	unsigned long csz = 0, tsz = 0, i;
	const char *cs, *hit = NULL;
	const uint32_t *tx;
	if (!sky)
		return;
	for (i = 0; i < 3; i++) {
		void *sym;
		uint32_t *st, jmp[4];
		if (ag_st[i].patched || !(sym = dlsym(sky, sk[i].nm)) ||
		    !(st = ag_find_stub(sym)))
			continue;
		memcpy(ag_st[i].saved, st, sizeof(ag_st[i].saved));
		mak4_code_jump_words(jmp, sk[i].fn);
		ag_st[i].orig = sym;
		if (!ag_patch_stub(st, jmp)) {
			ag_st[i].stub = st;
			ag_st[i].patched = 1;
		}
	}
	if (ag_obs_slot || !(orig = dlsym(sky, osym)))
		return;
	cs = (const char *)main_sect("__TEXT", "__cstring", &csz);
	for (i = 0; cs && !hit && i + sizeof(osym) <= csz; i++)
		if (!memcmp(cs + i, osym, sizeof(osym)))
			hit = cs + i;
	tx = hit ? (const uint32_t *)main_sect("__TEXT", "__text", &tsz) :
	           NULL;
	for (i = 0; tx && i + 6 <= tsz / 4; i++) {
		void **slot;
		dispatch_once_t *once = NULL;
		if ((tx[i] & 0x9f00001fu) != 0x90000001u ||
		    (tx[i + 1] & 0xffc003ffu) != 0x91000021u ||
		    mak4_arm64_adrp_add(&tx[i]) != (uintptr_t)hit ||
		    tx[i + 2] != 0x92800020u ||
		    (tx[i + 3] & 0xfc000000u) != 0x94000000u ||
		    (tx[i + 4] & 0x9f00001fu) != 0x90000008u ||
		    (tx[i + 5] & 0xffc003ffu) != 0xf9000100u)
			continue;
		slot = (void **)(mak4_arm64_adrp(&tx[i + 4], NULL) +
		                 (uintptr_t)((tx[i + 5] >> 10) & 0xfffu) * 8);
		if (i >= 9 && (tx[i - 9] & 0x9f00001fu) == 0x90000000u &&
		    (tx[i - 8] & 0xffc003ffu) == 0x91000000u)
			once = (dispatch_once_t *)mak4_arm64_adrp_add(
				&tx[i - 9]);
		if (!__atomic_load_n(&(*slot), __ATOMIC_ACQUIRE) && once)
			dispatch_once(once, ^{
				      });
		ag_obs_orig =
			__atomic_load_n(&(*slot), __ATOMIC_ACQUIRE) ?
				__atomic_load_n(&(*slot), __ATOMIC_ACQUIRE) :
				orig,
		ag_obs_slot = slot,
		__atomic_store_n(&(*slot), ((void *)h_slsobs),
		                 __ATOMIC_RELEASE);
		return;
	}
}
static void
ag_unhook_sky(void)
{
	size_t i;
	if (ag_obs_slot) {
		__atomic_store_n(&(*ag_obs_slot), ag_obs_orig,
		                 __ATOMIC_RELEASE);
		ag_obs_slot = NULL;
		ag_obs_orig = NULL;
	}
	for (i = 0; i < 3; i++)
		if (ag_st[i].patched && ag_st[i].stub &&
		    !ag_patch_stub(ag_st[i].stub, ag_st[i].saved)) {
			ag_st[i].patched = 0;
			ag_st[i].stub = NULL;
			ag_st[i].orig = NULL;
		}
}
static void
cagtm(void)
{
	DROPOBS(mak4_nc(), &agobs);
	mak4_cancel_source(&agtm);
	__atomic_store_n(&agrest, 0, __ATOMIC_RELEASE);
	mak4_hook_remove(&nch);
}
static const char ag_nf_name[] =
	"kSLSCoordinatedMenuBarAgentUpdateNotificationName";
static void
ag_finish(void *ctx)
{
	mach_port_t pt;
	void *raw = NULL, *pl;
	mach_msg_type_number_t len = 0;
	id d, nc, inf;
	int run = __atomic_load_n(&agrest, __ATOMIC_ACQUIRE), ok;
	(void)ctx, cagtm();
	if (!run || !agmp || !agrg || !aglnc || !MACH_PORT_VALID(pt = agmp()))
		return;
	ok = agrg(pt, 1, &raw, &len) == KERN_SUCCESS && raw && len;
	pl = ok ? objc_autoreleasePoolPush() : NULL;
	d = ok ? MSG2(id, CLS("NSData"), "dataWithBytes:length:", const void *,
	              raw, unsigned long, len) :
	         nil;
	if (raw && len)
		vm_deallocate(mach_task_self(), (vm_address_t)raw, len);
	if (!ok)
		return;
	if (d && (nc = aglnc()) &&
	    (inf = MSG2(id, CLS("NSDictionary"),
	                "dictionaryWithObject:forKey:", id, d, id,
	                STR("update"))))
		MSG3(void, nc, "postNotificationName:object:userInfo:", id,
		     agnf ? (id)agnf : STR(ag_nf_name), id, nil, id, inf);
	objc_autoreleasePoolPop(pl);
}
static void
ag_post(id s, SEL c, id nm, id obj, id inf)
{
	IMP orig;
	if (__atomic_load_n(&agrest, __ATOMIC_ACQUIRE) && aglnc &&
	    s == aglnc() &&
	    (agnf ? mak4_eq(nm, (id)agnf) : mak4_eq_cstr(nm, ag_nf_name)))
		return;
	if ((orig = __atomic_load_n(&nc_orig, __ATOMIC_ACQUIRE) ?
	                    __atomic_load_n(&nc_orig, __ATOMIC_ACQUIRE) :
	                    nch.original))
		((void (*)(id, SEL, id, id, id))orig)(s, c, nm, obj, inf);
}
static int
ag_hook_nc(void)
{
	return mak4_hook_admit(&nch, "NSNotificationCenter",
	                       "postNotificationName:object:userInfo:",
	                       "v40@0:8@16@24@32", 0, 0, (IMP)ag_post) ?
	               (__atomic_store_n(&nc_orig, nch.original,
	                                 __ATOMIC_RELEASE),
	                1) :
	               0;
}
void
mak4_status_agent_retire(void)
{
	id ws;
	unsigned long i, n;
	cagtm();
	if (!objc_getClass(AG_CLS))
		return;
	ewh();
	mak4_hook_admit(&agh, AG_CLS,
	                "initWithContentRect:styleMask:backing:defer:",
	                "@68@0:8" DRECT "16Q48Q56B64", 0, 0, (IMP)sh_agi);
	__atomic_store_n(&ag_sky_hits, 0, __ATOMIC_RELEASE);
	__atomic_store_n(&agret, 1, __ATOMIC_RELEASE);
	ag_hook_sky();
	for (ws = MID(NSApp, "windows"), i = 0, n = mak4_count(ws); i < n; i++)
		ragw(mak4_at(ws, i));
	mak4_status_compact_memory(1);
}
void
mak4_status_agent_restore(void)
{
	id all, w, st;
	int had = awins != nil || agret,
	    was = __atomic_load_n(&agrest, __ATOMIC_ACQUIRE), need,
	    invoked = 0;
	void *wc, *sws, *swt, *ea, **wt;
	mfn fn;
	unsigned long i, n;
	BOOL relv;
	mak4_status_compact_cancel();
	__atomic_store_n(&agret, 0, __ATOMIC_RELEASE);
	ag_unhook_sky();
	cagtm();
	mak4_hook_remove(&agh);
	for (all = MID(awins, "allObjects"), i = 0, n = mak4_count(all); i < n;
	     i++)
		w = mak4_at(all, i), st = mak4_assoc(w, &agk),
		relv = mak4_flag(mak4_get(st, "released")) ? YES : NO,
		ag_rwin(st), mak4_setassoc(w, &agk, nil),
		MV1(w, "setReleasedWhenClosed:", BOOL, relv);
	mak4_assign((&awins), 0);
	if (!scret)
		for (all = MID(rscenes, "allObjects"), i = 0,
		    n = mak4_count(all);
		     i < n; i++)
			mak4_status_scene_restore_window(mak4_at(all, i));
	uwh();
	need = had || cdwins(1) > 0;
	if (!objc_getClass(AG_CLS) || (!need && !was && cdwins(0) > 0) ||
	    !res_sky())
		return;
	if (need && loc_agm(&wc, &sws, &swt, &wt, &fn, &ea))
		ag_hook_nc() ? __atomic_store_n(&agrest, 1, __ATOMIC_RELEASE) :
			       (void)0,
			fn(sws, swt, ea, (void *)object_getClass((id)wc), wt,
			   wc),
			invoked = 1;
	__atomic_store_n(&agrest, 1, __ATOMIC_RELEASE);
	if (!invoked)
		return ag_finish(NULL);
	if (cdwins(0) == 0)
		return arm_tm(&agtm, 25, ag_finish, NULL);
	mak4_assign(
		(&agobs),
		mak4_addobs(mak4_nc(), NSWindowWillCloseNotification, 0, 0,
		            ^(id n) {
			      id cw = MID(n, "object");
			      if (__atomic_load_n(&agrest, __ATOMIC_ACQUIRE) &&
			          IS(cw, objc_getClass(AG_CLS)) &&
			          cdwins_ex(0, cw) == 0)
				      dispatch_async_f(
					      dispatch_get_main_queue(), NULL,
					      ag_finish);
			    })),
		arm_tm(&agtm, 500, ag_finish, NULL);
}
unsigned long
mak4_status_agent_sky_hits(void)
{
	return __atomic_load_n(&ag_sky_hits, __ATOMIC_ACQUIRE);
}
int
mak4_status_agent_ready(void)
{
	return !agret && !scret &&
	       !__atomic_load_n(&agrest, __ATOMIC_ACQUIRE) && !awins &&
	       !agobs && !agtm && !cmptm && !ag_obs_slot &&
	       !ag_st[0].patched && !ag_st[1].patched && !ag_st[2].patched &&
	       !agh.method && !nch.method && !rscenes && !wh[W_ORD].method &&
	       !wh[W_FNT].method;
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
		if (!mak4_status_scene_retired(w) && !scready(v, k))
			continue;
		if (!(g = MSG1(id, scs, "objectForKey:", id, k))) {
			g = mak4_arr();
			mak4_set(scs, k, g);
		}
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
	return mak4_method(object_getClass(t), a, "B16@0:8", 0) &&
	       MSG_SEL(BOOL, t,
	               sec ? MAK4_SEL("accessibilityPerformShowMenu") :
	                     MAK4_SEL("accessibilityPerformPress"));
}
