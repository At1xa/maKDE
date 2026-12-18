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
#include <pthread.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#include "../inject/calls.h"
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
                 mkd_assign(((p)), 0)) :               \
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
#define W_SF 2
#define W_CSZ 3
#define W_CNT 4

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
	struct mkd_addhook h[H_CNT];
};
struct srec {
	int pid;
	char k[3][96];
	struct mkd_banner_slot s;
};
typedef void __attribute__((swiftcall)) (*mfn)(
	void *, void *, void *, void *, void *,
	void *__attribute__((swift_context)));

static const char *const sch = "org.makde.panel.banner-slots";
static const char *const rch = "org.makde.panel.banner-slots-request";
static const char *const skeys[3] = { "applet", "scene", "autosave" };
static char sck, agk;
static id rscenes, awins, pjson, oslots, oreq, swins, agobs;
static int agret, scret, ioout, agrest, b_act, rgrd, plc, cmpfull;
static unsigned long b_plc, ag_sky_hits, cmpgen;
static const char *b_st = "off";
static mkd_banner_local_fn lfn;
static mkd_banner_walk_fn wfn;
static void (*sc_cb)(void);
static struct mkd_hook wh[W_CNT], agh, nch;
static IMP wh_orig[W_CNT], agh_orig, nc_orig;
static Class ag_cls;
static int ag_cls_checked;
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

__attribute__((weak, visibility("hidden"))) dispatch_group_t
mkd_calls(void)
{
	return NULL;
}
static dispatch_group_t
sw_calls_enter(void)
{
	dispatch_group_t g = mkd_calls();
	if (g)
		dispatch_group_enter(g);
	return g;
}
static void
sw_calls_leave(dispatch_group_t *g)
{
	if (*g)
		dispatch_group_leave(*g);
}
static Class
get_ag_cls(void)
{
	if (!__atomic_load_n(&ag_cls_checked, __ATOMIC_ACQUIRE)) {
		Class c = objc_getClass(AG_CLS);
		__atomic_store_n(&ag_cls, c, __ATOMIC_RELEASE);
		__atomic_store_n(&ag_cls_checked, 1, __ATOMIC_RELEASE);
		return c;
	}
	return __atomic_load_n(&ag_cls, __ATOMIC_RELAXED);
}

id
mkd_obj_getter(id o, const char *s)
{
	static struct {
		Class cls;
		const char *name;
		SEL sel;
		int ok;
	} cache[32];
	Class cls;
	size_t idx;
	SEL sl;
	Method m;
	int ok;

	if (!o || !s)
		return 0;
	cls = object_getClass(o);
	idx = (((uintptr_t)cls >> 4) ^ ((uintptr_t)s >> 2)) & 31;
	if (pthread_main_np() && cache[idx].cls == cls &&
	    cache[idx].name == s)
		return cache[idx].ok ?
		               ((id (*)(id, SEL))objc_msgSend)(o,
		                                               cache[idx].sel) :
		               0;
	sl = sel_registerName(s);
	m = class_getInstanceMethod(cls, sl);
	ok = m && !strcmp(method_getTypeEncoding(m), "@16@0:8");
	if (pthread_main_np()) {
		cache[idx].cls = cls;
		cache[idx].name = s;
		cache[idx].sel = sl;
		cache[idx].ok = ok;
	}
	return ok ? ((id (*)(id, SEL))objc_msgSend)(o, sl) : 0;
}
static const char *
u8(id v)
{
	return mkd_kind(v, "NSString") && mkd_length(v) ? mkd_utf8(v) :
	                                                    NULL;
}
static id
ensure_weak(id *slot, int map)
{
	if (!*slot)
		*slot = (id)CFRetain(map ? mkd_weakmap() : mkd_weakset());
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
mkd_addhook_set(struct mkd_addhook *h, Class t, const char *sel,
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
mkd_addhook_next(const struct mkd_addhook *h, SEL s)
{
	return h->orig ? h->orig :
	                 class_getMethodImplementation(
				 class_getSuperclass(h->type), s);
}
void
mkd_addhook_rm(struct mkd_addhook *h, const char *sel, IMP ours, int fin)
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
mkd_status_compact_cancel(void)
{
	++cmpgen;
	cmpfull = 0;
	mkd_cancel_source(&cmptm);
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
	mkd_status_compact_cancel();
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
		    mkd_method(object_getClass(NSApp),
		                "_callMemoryPressureHandlers", "v16@0:8", 0))
			MV(NSApp, "_callMemoryPressureHandlers");
	}
	ca_blk ? ca_blk() : (ca_col ? ca_col(1) : (void)0);
	vm_purgable_control(mach_task_self(), 0, VM_PURGABLE_PURGE_ALL, &st);
	malloc_zone_pressure_relief(NULL, 0);
	objc_autoreleasePoolPop(pl);
}
void
mkd_status_compact_memory(int full)
{
	if (pthread_main_np()) {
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
spush(int pid, const char *const ks[3], const struct mkd_banner_slot *s)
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
fslot(const char *const ks[3], struct mkd_banner_slot *out)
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
	const char *ax = u8(mkd_obj_getter(w, "accessibilityIdentifier"));
	const char *iv = u8(mkd_obj_getter(w, "identifier")), *s;
	id it;
	if (ax && strcasestr(ax, "system-banner"))
		return ax;
	if (iv && strcasestr(iv, "system-banner"))
		return iv;
	if ((s = ax ? ax : iv) || !full)
		return s;
	it = mkd_ivar_obj(mkd_ivar_obj(w, "controller"), "statusItem");
	s = u8(mkd_ivar_obj(it, "_sceneIdentifier"));
	return s ? s : u8(mkd_obj_getter(it, "autosaveName"));
}
static int
is_agban(id w)
{
	const char *s = w ? bident(w, 0) : NULL;
	return w && ((s && strcasestr(s, "system-banner")) ||
	             ML(w, "level") >= 101);
}
static int
rslot(id w, struct mkd_banner_slot *out)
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
	struct mkd_banner_slot sl = { 0 };
	struct PopupMargin m = { 0 };
	id sc, ls;
	CGRect scr, sr;
	CGPoint pt;
	if (!w || sz.width <= 0 || sz.height <= 0 || !rslot(w, &sl))
		return 0;
	if (c && c->ag && fabs(sz.width - 367) < 1 && sz.height >= 120 &&
	    sz.height <= 260)
		m = (struct PopupMargin){ 9.5, 30.5, 75.5, 30.5 };
	sr = CGRectMake(sl.x, sl.y, sl.w, sl.h);
	if (!(sc = mkd_screen_for_rect(sr)) && !(sc = MID(w, "screen")) &&
	    !(sc = MC("NSScreen", "mainScreen")) &&
	    mkd_count((ls = mkd_screens())))
		sc = mkd_at(ls, 0);
	if (!sc)
		return 0;
	scr = mkd_frame(sc);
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
		rc = mkd_dict();
		mkd_set(swins, w, rc);
	}
	if (lv < 101)
		(mkd_get(rc, "level") ?
		         (void)0 :
		         mkd_put(rc, "level", mkd_integer(lv))),
			MV1(w, "setLevel:", long, 101L);
	if (!(bh & 0x53UL))
		(mkd_get(rc, "behavior") ?
		         (void)0 :
		         mkd_put(rc, "behavior", mkd_num_u(bh))),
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
static void ag_retire_if_backed(id);
static void
h_setfrm(id s, SEL c, int hi, CGRect f, BOOL d, BOOL a, int has_a)
{
	const struct bcls *b = fbcls(s);
	IMP nx = b ? mkd_addhook_next(&b->h[hi], c) : NULL;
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
	ag_retire_if_backed(s);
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
		b ? mkd_addhook_next(&b->h[is_ord ? H_ORD : H_FNT], c) : NULL;
	int wi = is_ord ? W_ORD : W_FNT;
	if (!nx)
		return;
	if (b_act && (is_ord ? (!b->ag || is_agban(s)) : is_agban(s))) {
		if (is_ord && b->ag && !p && rgrd)
			return;
		if (!is_ord || p) {
			CGRect cur = mkd_frame(s), pl;
			SEL fs = MKD_SEL("setFrame:display:");
			if (cframe(s, b, cur.size, &pl) &&
			    (fabs(cur.origin.x - pl.origin.x) > .5 ||
			     fabs(cur.origin.y - pl.origin.y) > .5)) {
				++b_plc;
				++plc;
				((void (*)(id, SEL, CGRect,
				           BOOL))mkd_addhook_next(&b->h[H_FRM],
				                                  fs))(s, fs,
				                                       pl, NO);
				--plc;
			}
			evis(s);
		}
		if (b->ag && wh[wi].method) {
			IMP w0 = __atomic_load_n(&wh_orig[wi],
			                         __ATOMIC_ACQUIRE);
			nx = w0 ? w0 : wh[wi].original;
		}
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
	    (nx = mkd_addhook_next(&b->h[H_TRM], c)))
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
      const struct mkd_banner_slot *s, void *ctx)
{
	const char *ks[3] = { ap, sc, au };
	id d;
	size_t i;
	if (!s || !s->valid || s->w <= 0 || s->h <= 0)
		return;
	spush(0, ks, s);
	d = mkd_dict();
	for (i = 0; i < 3; i++)
		if (ks[i] && *ks[i])
			mkd_set(d, STR(skeys[i]), STR(ks[i]));
	mkd_put(d, "frame",
	         NSStringFromRect(CGRectMake(s->x, s->y, s->w, s->h)));
	if (!isnan(s->edge))
		mkd_put(d, "edge", mkd_number(s->edge));
	mkd_put(d, "spacing", mkd_number(s->spacing));
	mkd_add((id)ctx, d);
}
static void
bcast(id arr, int force)
{
	id bd = mkd_dict(), msg;
	mkd_put(bd, "pid", mkd_integer(getpid()));
	mkd_put(bd, "slots", (arr ? arr : mkd_arr()));
	if (!(msg = mkd_remote_encode(bd)) ||
	    (!force &&
	     ((pjson && mkd_eq(pjson, msg)) || (!pjson && !mkd_count(arr)))))
		return;
	mkd_assign((&pjson), msg);
	mkd_dnc_post(mkd_remote_channel(sch), msg, 0);
}
static void
aprem_str(id obj)
{
	id dec, arr, pv, d, fs, ed, sp;
	int pid = -1;
	unsigned long i, n;
	size_t j;
	if (!b_act || !u8(obj))
		return;
	dec = mkd_remote_decode(obj);
	if (mkd_kind(dec, "NSArray"))
		arr = dec;
	else if (mkd_kind(dec, "NSDictionary") &&
	         mkd_kind(((arr = mkd_get(dec, "slots"))), "NSArray")) {
		if (mkd_kind(((pv = mkd_get(dec, "pid"))), "NSNumber") &&
		    (pid = MSG(int, pv, "intValue")) == getpid())
			return;
		pid = pid > 0 ? pid : -1;
	} else
		return;
	sdrop(pid);
	for (i = 0, n = mkd_count(arr); i < n; i++) {
		const char *ks[3];
		CGRect f;
		struct mkd_banner_slot s;
		if (!mkd_kind(((d = mkd_at(arr, i))), "NSDictionary") ||
		    !u8((fs = mkd_get(d, "frame"))) ||
		    mkd_empty_rect((f = NSRectFromString(fs))))
			continue;
		ed = mkd_get(d, "edge");
		sp = mkd_get(d, "spacing");
		s = (struct mkd_banner_slot){
			f.origin.x,
			f.origin.y,
			f.size.width,
			f.size.height,
			mkd_kind(ed, "NSNumber") ? mkd_double(ed) : NAN,
			mkd_kind(sp, "NSNumber") ? mkd_double(sp) : 0,
			1
		};
		for (j = 0; j < 3; j++)
			ks[j] = u8(mkd_get_string(d, skeys[j]));
		spush(pid, ks, &s);
	}
}
static void
aprem(id note)
{
	aprem_str(MID(note, "object"));
}
void
mkd_status_banner_set_slots_for_test(const char *json)
{
	if (!json || !*json) {
		sdrop(-2);
		return;
	}
	aprem_str(STR(json));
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
				r |= mkd_addhook_set(&bc[i].h[k], t, bsp[k].s,
				                      bsp[k].e, bsp[k].f);
			else if (mode == 2)
				mkd_addhook_rm(&bc[i].h[k], bsp[k].s,
				                bsp[k].f, fin);
		}
	}
	return r;
}
void
mkd_status_banner_install(mkd_banner_local_fn ll, mkd_banner_walk_fn ws)
{
	id q;
	int hooked;
	lfn = ll;
	wfn = ws;
	b_plc = 0;
	hooked = bhooks_op(1, 0);
	b_st = hooked ? "on" : "unavailable";
	if (!hooked && !ws) {
		b_act = 0;
		return;
	}
	b_act = 1;
	q = MC("NSOperationQueue", "mainQueue");
	if (!oslots)
		mkd_assign((&oslots),
		            mkd_addobs(mkd_dnc(), mkd_remote_channel(sch),
		                        0, q, ^(id n) {
					  aprem(n);
					}));
	if (!oreq)
		mkd_assign(
			(&oreq),
			mkd_addobs(
				mkd_dnc(), mkd_remote_channel(rch), 0, q,
				^(id n) {
				  size_t j;
				  (void)n;
				  for (j = 0; b_act && pjson && j < nsl; j++)
					  if (!slots[j].pid)
						  return mkd_dnc_post(
							  mkd_remote_channel(
								  sch),
							  pjson, 0);
				}));
	if (bc[2].h[H_ORD].hooked)
		mkd_dnc_post(mkd_remote_channel(rch), 0, 0);
}
void
mkd_status_banner_uninstall(int fin)
{
	id ks, w, rc, v;
	unsigned long j, n;
	b_act = rgrd = plc = 0;
	b_st = "off";
	lfn = NULL;
	wfn = NULL;
	for (ks = mkd_map_keys(swins), j = 0,
	    n = mkd_count(ks);
	     j < n; j++) {
		if (!(rc = MSG1(id, swins, "objectForKey:", id,
		                ((w = mkd_at(ks, j))))))
			continue;
		if ((v = mkd_get(rc, "level")))
			MV1(w, "setLevel:", long, ML(v, "longValue"));
		if ((v = mkd_get(rc, "behavior")))
			MV1(w, "setCollectionBehavior:", unsigned long,
			    MSG(unsigned long, v, "unsignedLongValue"));
	}
	mkd_assign((&swins), 0);
	DROPOBS(mkd_dnc(), &oslots);
	DROPOBS(mkd_dnc(), &oreq);
	sdrop(-2);
	mkd_assign((&pjson), 0);
	bhooks_op(2, fin);
}
void
mkd_status_banner_retire_guard(int a)
{
	rgrd = a != 0;
}
const char *
mkd_status_banner_state(void)
{
	return b_st;
}
unsigned long
mkd_status_banner_placements(void)
{
	return b_plc;
}
void
mkd_status_banner_publish_slots(void)
{
	id nx;
	if (b_act && wfn) {
		sdrop(0);
		nx = mkd_arr();
		wfn(eslot, nx);
		bcast(nx, 0);
	}
}
void
mkd_status_banner_clear_slots(void)
{
	sdrop(0);
	if (pjson) {
		bcast(mkd_arr(), 1);
		mkd_assign((&pjson), 0);
	}
}
int
mkd_status_banner_ready(void)
{
	return !b_act && !rgrd && !plc && !oslots && !oreq && !nsl && !pjson &&
	       !swins && bhooks_op(0, 0);
}
int
mkd_status_scene_builtin(const char *s)
{
	return s && !strncmp(s, EX, sizeof(EX) - 1);
}
const char *
mkd_status_scene_applet(const char *idv)
{
	static const char *const tb[7] = { "battery",       "bluetooth",
	                                   "controlcenter", "keyboard",
	                                   "now-playing",   "sound",
	                                   "wifi" };
	size_t i;
	if (!mkd_status_scene_builtin(idv))
		return NULL;
	for (i = 0; i < 7; i++)
		if (!strcmp(tb[i], idv + sizeof(EX) - 1))
			return i == 4 ? "nowplaying" : tb[i];
	return NULL;
}
int
mkd_status_scene_window(void *w)
{
	static Class scene_cls;
	static int checked;
	if (!w)
		return 0;
	if (!checked) {
		Class t = objc_getClass("AppKit.NSHostedViewSceneWindow");
		Class ak = objc_getClass("NSWindow");
		if (ak) {
			const char *im = t ? class_getImageName(t) : NULL;
			const char *ai = class_getImageName(ak);
			scene_cls = (im && ai && !strcmp(im, ai)) ? t : Nil;
			checked = 1;
		}
	}
	return scene_cls && IS((id)w, scene_cls);
}
static id
scit(id v, unsigned d)
{
	id ks, c;
	unsigned long i, n;
	if (!v)
		return nil;
	if (mkd_eqs(mkd_obj_getter(v, "accessibilityRole"),
	             "AXMenuBarItem") &&
	    mkd_method(object_getClass(v), "accessibilityPerformPress",
	                "B16@0:8", 0))
		return v;
	if (!d ||
	    !mkd_kind(((ks = mkd_obj_getter(v, "accessibilityChildren"))),
	               "NSArray"))
		return nil;
	for (i = 0, n = mkd_count(ks); i < n; i++)
		if ((c = scit(mkd_at(ks, i), d - 1)))
			return c;
	return nil;
}
void *
mkd_status_scene_item(void *v)
{
	return scit(v, 3);
}
static unsigned long
cdwins_ex(int dead_only, id skip)
{
	Class ag = get_ag_cls();
	id ws = NSApp && ag ? MID(NSApp, "windows") : 0;
	unsigned long i, n = mkd_count(ws), c = 0;
	for (i = 0; i < n; i++) {
		id w = mkd_at(ws, i);
		if (w != skip)
			c += IS(w, ag) &&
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
			mkd_set(ly, l,
			         mkd_integer(
					 (MB(l, "isEnabled") ? 1 : 0) |
					 (mkd_responds(l, "tracksLuma") ?
					          2 | (MB(l, "tracksLuma") ?
					                       4 :
					                       0) :
					          0)));
		MV1(l, "setEnabled:", BOOL, NO);
		if (mkd_responds(l, "setTracksLuma:"))
			MV1(l, "setTracksLuma:", BOOL, NO);
	}
	for (ss = MID(l, "sublayers"), i = 0, n = mkd_count(ss); i < n; i++)
		ag_qlayer(mkd_at(ss, i), ly, bdc, dep + 1);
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
		for (ss = MID(v, "subviews"), i = 0, n = mkd_count(ss); i < n;
		     i++)
			has_sc |= ag_qview(mkd_at(ss, i), hv, ly, bdc, 0,
			                   hide, dep + 1);
	if (hide && !is_root && !has_sc && !MB(v, "isHidden")) {
		mkd_add(hv, v);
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
	if (hide && !(hv = mkd_get(st, "hidden"))) {
		hv = mkd_weakset();
		mkd_put(st, "hidden", hv);
	}
	if (!(ly = mkd_get(st, "layers"))) {
		ly = mkd_weakmap();
		mkd_put(st, "layers", ly);
	}
	ag_qview(cv, hv, ly, objc_getClass("CABackdropLayer"), 1, hide, 0);
}
static void
ag_rwin(id st)
{
	id ly = st ? mkd_get(st, "layers") : nil, ks, l, rec, v;
	unsigned long i, n;
	for (ks = mkd_map_keys(ly), i = 0,
	    n = mkd_count(ks);
	     i < n; i++)
		if ((rec = MSG1(id, ly, "objectForKey:", id,
		                ((l = mkd_at(ks, i)))))) {
			long fl = mkd_int(rec);
			MV1(l, "setEnabled:", BOOL, (fl & 1) != 0);
			if ((fl & 2) && mkd_responds(l, "setTracksLuma:"))
				MV1(l, "setTracksLuma:", BOOL, (fl & 4) != 0);
		}
	for (ks = MID((st ? mkd_get(st, "hidden") : nil), "allObjects"),
	    i = 0, n = mkd_count(ks);
	     i < n; i++)
		if ((v = mkd_at(ks, i)))
			MV1(v, "setHidden:", BOOL, NO);
}
static id
eag(id w, int wd, int rl)
{
	id st = w ? mkd_assoc(w, &agk) : nil;
	if (st)
		return st;
	st = mkd_dict();
	mkd_put(st, "wanted", mkd_boolean(wd));
	mkd_put(st, "released", mkd_boolean(rl));
	mkd_put(st, "termed", mkd_boolean(0));
	mkd_setassoc(w, &agk, st);
	mkd_add(ensure_weak(&awins, 0), w);
	return st;
}
static void
ragw(id w)
{
	id st;
	if (!IS(w, get_ag_cls()))
		return;
	if (!(st = mkd_assoc(w, &agk))) {
		st = eag(w, MB(w, "isVisible"), MB(w, "isReleasedWhenClosed"));
		MV1(w, "setReleasedWhenClosed:", BOOL, NO);
	}
	ag_qwin(w, st, 1);
	if (ML(w, "windowNumber") > 0) {
		++ioout;
		MV1(w, "orderOut:", id, nil);
		--ioout;
		if (mkd_method(object_getClass(w), "_termWindowIfOwner",
		               "v16@0:8", 0)) {
			MV(CLS("CATransaction"), "flush");
			MV(w, "_termWindowIfOwner");
			mkd_put(st, "termed", mkd_boolean(1));
		}
	}
}
static void
ag_retire_if_backed(id s)
{
	if (!ioout && __atomic_load_n(&agret, __ATOMIC_ACQUIRE) && s &&
	    IS(s, get_ag_cls()) && ML(s, "level") == 24 &&
	    ML(s, "windowNumber") > 0 && !is_agban(s))
		ragw(s);
}
static id
sckey(id w, id *vo)
{
	id v = MID(w, "contentView"), tg = mkd_status_scene_item(v);
	id k = mkd_obj_getter(tg, "accessibilityIdentifier");
	if (vo)
		*vo = v;
	return mkd_kind(k, "NSString") && mkd_length(k) ? k : nil;
}
static int
scready(id v, id k)
{
	CGSize sz;
	if (mkd_status_scene_builtin(mkd_utf8(k)))
		return 1;
	if (!v || !MID(v, "layer") || MB(v, "isHidden"))
		return 0;
	sz = mkd_bounds(v).size;
	return isfinite(sz.width) && isfinite(sz.height) && sz.width > 0 &&
	       sz.height > 0;
}
static int
try_retire_sc(id s)
{
	id v, k, st;
	if (!(k = sckey(s, &v)) || !scready(v, k))
		return 0;
	mkd_status_scene_retire_window(s);
	if ((st = mkd_assoc(s, &sck)))
		mkd_put(st, "wanted", mkd_boolean(1));
	return 1;
}
static int
trord(id s, int sh)
{
	id st = s ? mkd_assoc(s, &sck) : nil;
	if (st)
		return (sh || !ioout) ?
		               (mkd_put(st, "wanted", mkd_boolean(sh)), sh) :
		               sh;
	if (sh && scret && mkd_status_scene_window(s))
		return try_retire_sc(s) ? (sc_cb ? (sc_cb(), 1) : 1) : 0;
	if (agret && IS(s, get_ag_cls())) {
		if (!(st = mkd_assoc(s, &agk)))
			st = eag(s, sh, MB(s, "isReleasedWhenClosed"));
		else if (sh || !ioout)
			mkd_put(st, "wanted", mkd_boolean(sh));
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
	int wi = is_ord ? W_ORD : W_FNT;
	IMP orig = __atomic_load_n(&wh_orig[wi], __ATOMIC_ACQUIRE);
	if (!orig)
		orig = wh[wi].original;
	if (trord(s, sh) || !orig)
		return;
	is_ord ? ((void (*)(id, SEL, long, long))orig)(s, c, p, o) :
		 ((void (*)(id, SEL))orig)(s, c);
	if (sh && scret && mkd_status_scene_window(s) && !mkd_assoc(s, &sck)) {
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
static void
sh_sf(id s, SEL c, CGRect f, BOOL disp)
{
	IMP orig;
	if (f.size.height <= 0 && s && mkd_assoc(s, &sck))
		return;
	if ((orig = __atomic_load_n(&wh_orig[W_SF], __ATOMIC_ACQUIRE)))
		((void (*)(id, SEL, CGRect, BOOL))orig)(s, c, f, disp);
	ag_retire_if_backed(s);
}
static void
sh_csz(id s, SEL c, CGSize sz)
{
	IMP orig;
	if (sz.height <= 0 && s && mkd_assoc(s, &sck))
		return;
	if ((orig = __atomic_load_n(&wh_orig[W_CSZ], __ATOMIC_ACQUIRE)))
		((void (*)(id, SEL, CGSize))orig)(s, c, sz);
	ag_retire_if_backed(s);
}
static id
sh_agi(id s, SEL c, CGRect f, unsigned long st, unsigned long bk, BOOL df)
{
	typedef id (*fn)(id, SEL, CGRect, unsigned long, unsigned long, BOOL);
	IMP orig = __atomic_load_n(&agh_orig, __ATOMIC_ACQUIRE);
	id w = orig ? ((fn)orig)(s, c, f, st, bk, df) : nil;
	if (agret && w)
		ragw(w);
	return w;
}
static void
ewh(void)
{
	static const struct mkd_hook_desc d[W_CNT] = {
		{ "NSWindow", "orderWindow:relativeTo:", "v32@0:8q16q24", 0, 0,
		  (IMP)sh_ord },
		{ "NSWindow", "orderFrontRegardless", "v16@0:8", 0, 0,
		  (IMP)sh_fnt },
		{ "NSWindow", "setFrame:display:", "v52@0:8" DRECT "16B48", 0,
		  0, (IMP)sh_sf },
		{ "NSWindow", "setContentSize:", "v32@0:8{CGSize=dd}16", 0, 0,
		  (IMP)sh_csz },
	};
	size_t i;
	if (mkd_hook_table_install(wh, d, W_CNT))
		for (i = 0; i < W_CNT; i++)
			__atomic_store_n(&wh_orig[i], wh[i].original,
			                 __ATOMIC_RELEASE);
}
static void
uwh(void)
{
	if (!agret && !scret && (!rscenes || !mkd_count(rscenes))) {
		mkd_hook_table_remove(wh, W_CNT);
		mkd_assign((&rscenes), 0);
	}
}
void
mkd_status_scene_set_retire(int on, void (*cb)(void))
{
	scret = on != 0, sc_cb = scret ? cb : NULL, scret ? ewh() : uwh();
}
int
mkd_status_scene_retired(void *w)
{
	return w && mkd_assoc((id)w, &sck) != nil;
}
void
mkd_status_scene_retire_window(void *win)
{
	id w = win, st;
	int vis;
	if (!w || !mkd_status_scene_window(w) || mkd_assoc(w, &sck))
		return;
	vis = MB(w, "isVisible");
	ewh();
	st = mkd_dict();
	mkd_put(st, "wanted", mkd_boolean(vis));
	mkd_setassoc(w, &sck, st);
	mkd_add(ensure_weak(&rscenes, 0), w);
	if (vis) {
		++ioout;
		MV1(w, "orderOut:", id, nil);
		--ioout;
	}
	if (mkd_responds(w, "discardCachedImage"))
		MV(w, "discardCachedImage");
	ag_qwin(w, st, 0);
	mkd_status_compact_memory(1);
}
void
mkd_status_scene_restore_window(void *win)
{
	id w = win, st = w ? mkd_assoc(w, &sck) : nil;
	int wd;
	if (!st)
		return;
	wd = mkd_flag(mkd_get(st, "wanted"));
	ag_rwin(st);
	mkd_setassoc(w, &sck, nil);
	if (rscenes)
		MV1(rscenes, "removeObject:", id, w);
	if (wd)
		MV(w, "orderFrontRegardless");
	uwh();
}
void *
mkd_status_scene_representative(void *reps)
{
	id arr = reps, fb = nil, w;
	unsigned long i, n;
	if (!mkd_kind(arr, "NSArray"))
		return nil;
	for (i = 0, n = mkd_count(arr); i < n; i++) {
		w = mkd_at(arr, i);
		if (mkd_visible(w) && mkd_winnum(w) > 0)
			return w;
		if (!fb && mkd_winnum(w) > 0)
			fb = w;
	}
	return fb ? fb : (n ? mkd_at(arr, 0) : nil);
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
	struct mkd_ivar_desc iv[4] = {
		{ 0, "workspaceController", NULL, 0, NULL, &wco_ },
		{ 1, "environment", NULL, 0, NULL, &eo },
		{ 1, "windowDisplayItemControllers", NULL, 0, NULL, &wo },
		{ 2, "metricsDelegate", NULL, 0, NULL, &mo },
	};
	void *wc, *sws = NULL, *swt = NULL, *p, *ea, **wt;
	mfn fn;
	if (!mkd_bind_ivars(cs, iv, 4) || wco_ < 0 || eo < 0 || wo <= eo ||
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
				(void *)mkd_arm64_branch_target(&ins[i]),
				ptrauth_key_function_pointer, 0);
			agrg = ptrauth_sign_unauthenticated(
				(void *)mkd_arm64_branch_target(&ins[i + 4]),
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
		if (mkd_code_page_patch(tgt, w + off, n, NULL))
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
		    mkd_arm64_adrp_add(s) == (uintptr_t)slot)
			return s;
	}
	return NULL;
}
static int32_t
h_slswp(CFTypeRef tx, uint32_t wid, CFStringRef k, CFTypeRef v)
{
	typedef int32_t (*fn)(CFTypeRef, uint32_t, CFStringRef, CFTypeRef);
	dispatch_group_t g __attribute__((cleanup(sw_calls_leave))) =
		sw_calls_enter();
	void *orig;
	(void)g;
	if (SKY_DROP(wid))
		return 0;
	orig = __atomic_load_n(&ag_st[0].orig, __ATOMIC_ACQUIRE);
	return orig ? ((fn)orig)(tx, wid, k, v) : 0;
}
static int32_t
h_slssp(CFTypeRef tx, uint32_t wid, uint64_t sp, CFArrayRef rm)
{
	typedef int32_t (*fn)(CFTypeRef, uint32_t, uint64_t, CFArrayRef);
	dispatch_group_t g __attribute__((cleanup(sw_calls_leave))) =
		sw_calls_enter();
	void *orig;
	(void)g;
	if (SKY_DROP(wid))
		return 0;
	orig = __atomic_load_n(&ag_st[1].orig, __ATOMIC_ACQUIRE);
	return orig ? ((fn)orig)(tx, wid, sp, rm) : 0;
}
static int32_t
h_cgstag(uint32_t cid, uint32_t wid, const uint32_t *tags, int sz)
{
	typedef int32_t (*fn)(uint32_t, uint32_t, const uint32_t *, int);
	dispatch_group_t g __attribute__((cleanup(sw_calls_leave))) =
		sw_calls_enter();
	void *orig;
	(void)g;
	if (SKY_DROP(wid))
		return 0;
	orig = __atomic_load_n(&ag_st[2].orig, __ATOMIC_ACQUIRE);
	return orig ? ((fn)orig)(cid, wid, tags, sz) : 0;
}
static void
h_slsobs(CFTypeRef tx, uint32_t wid, int trusted)
{
	dispatch_group_t g __attribute__((cleanup(sw_calls_leave))) =
		sw_calls_enter();
	void *orig;
	(void)g;
	if (!SKY_DROP(wid) &&
	    (orig = __atomic_load_n(&ag_obs_orig, __ATOMIC_ACQUIRE)))
		((void (*)(CFTypeRef, uint32_t, int))orig)(tx, wid, trusted);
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
		mkd_code_jump_words(jmp, sk[i].fn);
		__atomic_store_n(&ag_st[i].orig, sym, __ATOMIC_RELEASE);
		if (!ag_patch_stub(st, jmp)) {
			ag_st[i].stub = st;
			ag_st[i].patched = 1;
		}
	}
	if (ag_obs_slot || !(orig = dlsym(sky, osym)))
		return;
	cs = (const char *)main_sect("__TEXT", "__cstring", &csz);
	hit = cs && csz >= sizeof(osym) ?
	              (const char *)memmem(cs, csz, osym, sizeof(osym)) :
	              NULL;
	tx = hit ? (const uint32_t *)main_sect("__TEXT", "__text", &tsz) :
	           NULL;
	for (i = 0; tx && i + 6 <= tsz / 4; i++) {
		void **slot;
		dispatch_once_t *once = NULL;
		if ((tx[i] & 0x9f00001fu) != 0x90000001u ||
		    (tx[i + 1] & 0xffc003ffu) != 0x91000021u ||
		    mkd_arm64_adrp_add(&tx[i]) != (uintptr_t)hit ||
		    tx[i + 2] != 0x92800020u ||
		    (tx[i + 3] & 0xfc000000u) != 0x94000000u ||
		    (tx[i + 4] & 0x9f00001fu) != 0x90000008u ||
		    (tx[i + 5] & 0xffc003ffu) != 0xf9000100u)
			continue;
		slot = (void **)(mkd_arm64_adrp(&tx[i + 4], NULL) +
		                 (uintptr_t)((tx[i + 5] >> 10) & 0xfffu) * 8);
		if (i >= 9 && (tx[i - 9] & 0x9f00001fu) == 0x90000000u &&
		    (tx[i - 8] & 0xffc003ffu) == 0x91000000u)
			once = (dispatch_once_t *)mkd_arm64_adrp_add(
				&tx[i - 9]);
		if (!__atomic_load_n(&(*slot), __ATOMIC_ACQUIRE) && once)
			dispatch_once(once, ^{
				      });
		{
			void *cur =
				__atomic_load_n(&(*slot), __ATOMIC_ACQUIRE);
			__atomic_store_n(&ag_obs_orig, cur ? cur : orig,
			                 __ATOMIC_RELEASE);
		}
		ag_obs_slot = slot;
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
		void *orig = __atomic_load_n(&ag_obs_orig, __ATOMIC_ACQUIRE);
		__atomic_store_n(&(*ag_obs_slot), orig, __ATOMIC_RELEASE);
		ag_obs_slot = NULL;
	}
	for (i = 0; i < 3; i++)
		if (ag_st[i].patched && ag_st[i].stub &&
		    !ag_patch_stub(ag_st[i].stub, ag_st[i].saved)) {
			ag_st[i].patched = 0;
			ag_st[i].stub = NULL;
		}
}
static int ag_coal, ag_sp_pend, ag_sp_self;
static dispatch_source_t ag_sptm;
static const char ag_nf_name[] =
	"kSLSCoordinatedMenuBarAgentUpdateNotificationName";
static const char ag_sp_name[] =
	"NSApplicationDidChangeScreenParametersNotification";
static void
cagtm(void)
{
	DROPOBS(mkd_nc(), &agobs);
	mkd_cancel_source(&agtm);
	mkd_cancel_source(&ag_sptm);
	__atomic_store_n(&agrest, 0, __ATOMIC_RELEASE);
	__atomic_store_n(&ag_coal, 0, __ATOMIC_RELEASE);
	__atomic_store_n(&ag_sp_pend, 0, __ATOMIC_RELEASE);
	mkd_hook_remove(&nch);
}
static void
ag_sp_fire(void *ctx)
{
	int post = __atomic_exchange_n(&ag_sp_pend, 0, __ATOMIC_ACQ_REL);
	id nc;
	void *pl;
	(void)ctx;
	mkd_cancel_source(&ag_sptm);
	__atomic_store_n(&ag_coal, 0, __ATOMIC_RELEASE);
	if (__atomic_load_n(&agret, __ATOMIC_ACQUIRE)) {
		/* A change of work area can recreate the backing of a retired
		 * bar without ordering it. Leave system banners alone. */
		id windows = MID(NSApp, "windows");
		Class bar = get_ag_cls();
		unsigned long i, n = mkd_count(windows);

		for (i = 0; i < n; i++) {
			id w = mkd_at(windows, i);

			if (IS(w, bar) && ML(w, "level") == 24 &&
			    ML(w, "windowNumber") > 0 && !is_agban(w))
				ragw(w);
		}
		return;
	}
	if (!__atomic_load_n(&agrest, __ATOMIC_ACQUIRE))
		mkd_hook_remove(&nch);
	if (!post)
		return;
	pl = objc_autoreleasePoolPush();
	if ((nc = mkd_nc())) {
		ag_sp_self = 1;
		MSG3(void, nc, "postNotificationName:object:userInfo:", id,
		     STR(ag_sp_name), id, NSApp, id, nil);
		ag_sp_self = 0;
	}
	objc_autoreleasePoolPop(pl);
}
static void
ag_finish(void *ctx)
{
	mach_port_t pt;
	void *raw = NULL, *pl;
	mach_msg_type_number_t len = 0;
	id d, nc, inf;
	int run = __atomic_load_n(&agrest, __ATOMIC_ACQUIRE), ok;
	(void)ctx;
	DROPOBS(mkd_nc(), &agobs);
	mkd_cancel_source(&agtm);
	__atomic_store_n(&agrest, 0, __ATOMIC_RELEASE);
	if (__atomic_load_n(&ag_coal, __ATOMIC_ACQUIRE))
		arm_tm(&ag_sptm, 350, ag_sp_fire, NULL);
	else
		mkd_hook_remove(&nch);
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
static inline int
nm_is(id nm, CFStringRef ref)
{
	return nm && ref &&
	       ((CFTypeRef)nm == (CFTypeRef)ref ||
	        CFEqual((CFTypeRef)nm, (CFTypeRef)ref));
}
static void
ag_post(id s, SEL c, id nm, id obj, id inf)
{
	static CFStringRef const sp_cf =
		CFSTR("NSApplicationDidChangeScreenParametersNotification");
	static CFStringRef const bl_cf = CFSTR(
		"kSLSCoordinatedMenuBarBlurredBackgroundChangeNotification"
		"Name");
	static CFStringRef const nf_cf =
		CFSTR("kSLSCoordinatedMenuBarAgentUpdateNotificationName");
	dispatch_group_t g __attribute__((cleanup(sw_calls_leave))) =
		sw_calls_enter();
	CFStringRef nf = agnf ? agnf : nf_cf;
	IMP orig;
	(void)g;
	if (__atomic_load_n(&agrest, __ATOMIC_ACQUIRE) && aglnc &&
	    s == aglnc() && nm_is(nm, nf))
		return;
	if (__atomic_load_n(&agret, __ATOMIC_ACQUIRE)) {
		if (nm_is(nm, sp_cf)) {
			if (pthread_main_np())
				arm_tm(&ag_sptm, 0, ag_sp_fire, NULL);
			return;
		}
		if (nm_is(nm, bl_cf))
			return;
		if (pthread_main_np() && nm_is(nm, nf))
			arm_tm(&ag_sptm, 50, ag_sp_fire, NULL);
	}
	if (__atomic_load_n(&ag_coal, __ATOMIC_ACQUIRE) && pthread_main_np() &&
	    !ag_sp_self) {
		if (nm_is(nm, sp_cf)) {
			__atomic_store_n(&ag_sp_pend, 1, __ATOMIC_RELEASE);
			arm_tm(&ag_sptm, 350, ag_sp_fire, NULL);
			return;
		}
		if (nm_is(nm, bl_cf))
			return;
	}
	orig = __atomic_load_n(&nc_orig, __ATOMIC_ACQUIRE);
	if (!orig)
		orig = __atomic_load_n(&nch.original, __ATOMIC_ACQUIRE);
	if (orig)
		((void (*)(id, SEL, id, id, id))orig)(s, c, nm, obj, inf);
}
static int
ag_hook_nc(void)
{
	return mkd_hook_admit(&nch, "NSNotificationCenter",
	                      "postNotificationName:object:userInfo:",
	                      "v40@0:8@16@24@32", 0, 0, (IMP)ag_post) ?
	               (__atomic_store_n(&nc_orig, nch.original,
	                                 __ATOMIC_RELEASE),
	                1) :
	               0;
}
void
mkd_status_agent_retire(void)
{
	id ws;
	Class c;
	unsigned long i, n;
	cagtm();
	c = get_ag_cls();
	if (!c && (c = objc_getClass(AG_CLS)))
		__atomic_store_n(&ag_cls, c, __ATOMIC_RELEASE);
	if (!c)
		return;
	ewh();
	if (mkd_hook_admit(&agh, AG_CLS,
	                   "initWithContentRect:styleMask:backing:defer:",
	                   "@68@0:8" DRECT "16Q48Q56B64", 0, 0, (IMP)sh_agi))
		__atomic_store_n(&agh_orig, agh.original, __ATOMIC_RELEASE);
	__atomic_store_n(&ag_sky_hits, 0, __ATOMIC_RELEASE);
	__atomic_store_n(&agret, 1, __ATOMIC_RELEASE);
	(void)ag_hook_nc();
	ag_hook_sky();
	for (ws = MID(NSApp, "windows"), i = 0, n = mkd_count(ws); i < n; i++)
		ragw(mkd_at(ws, i));
	mkd_status_compact_memory(1);
}
void
mkd_status_agent_restore(void)
{
	id all, show, w, st;
	int had = awins != nil || agret,
	    was = __atomic_load_n(&agrest, __ATOMIC_ACQUIRE), need,
	    invoked = 0;
	void *wc, *sws, *swt, *ea, **wt, *pl;
	mfn fn;
	unsigned long i, n;
	BOOL relv;
	mkd_status_compact_cancel();
	__atomic_store_n(&agret, 0, __ATOMIC_RELEASE);
	ag_unhook_sky();
	cagtm();
	mkd_hook_remove(&agh);
	pl = objc_autoreleasePoolPush();
	show = mkd_arr();
	for (all = MID(awins, "allObjects"), i = 0, n = mkd_count(all); i < n;
	     i++) {
		int wd, trm;
		long wn;
		w = mkd_at(all, i);
		st = mkd_assoc(w, &agk);
		wd = mkd_flag(mkd_get(st, "wanted"));
		trm = mkd_flag(mkd_get(st, "termed"));
		relv = mkd_flag(mkd_get(st, "released")) ? YES : NO;
		wn = ML(w, "windowNumber");
		if (!trm || wn > 0)
			ag_rwin(st);
		mkd_setassoc(w, &agk, nil);
		MV1(w, "setReleasedWhenClosed:", BOOL, relv);
		if (wd && !trm && wn > 0)
			mkd_add(show, w);
	}
	mkd_assign((&awins), 0);
	if (!scret)
		for (all = MID(rscenes, "allObjects"), i = 0,
		    n = mkd_count(all);
		     i < n; i++)
			mkd_status_scene_restore_window(mkd_at(all, i));
	uwh();
	for (i = 0, n = mkd_count(show); i < n; i++)
		if (!MB((w = mkd_at(show, i)), "isVisible"))
			MV(w, "orderFrontRegardless");
	if (cdwins(1) == 0 && cdwins(0) > 0) {
		Class ag = get_ag_cls();
		id ws = NSApp && ag ? MID(NSApp, "windows") : nil;
		for (i = 0, n = mkd_count(ws); i < n; i++) {
			w = mkd_at(ws, i);
			if (IS(w, ag) && !is_agban(w) &&
			    ML(w, "windowNumber") > 0 && !MB(w, "isVisible"))
				MV(w, "orderFrontRegardless");
		}
		MV(CLS("CATransaction"), "flush");
	}
	objc_autoreleasePoolPop(pl);
	need = cdwins(1) > 0;
	if (!get_ag_cls() || (!need && !was && !had && cdwins(0) > 0) ||
	    !res_sky())
		return;
	if (ag_hook_nc())
		__atomic_store_n(&ag_coal, 1, __ATOMIC_RELEASE);
	if (need && loc_agm(&wc, &sws, &swt, &wt, &fn, &ea)) {
		pl = objc_autoreleasePoolPush();
		if (nch.method)
			__atomic_store_n(&agrest, 1, __ATOMIC_RELEASE);
		fn(sws, swt, ea, (void *)object_getClass((id)wc), wt, wc);
		objc_autoreleasePoolPop(pl);
		invoked = 1;
	}
	__atomic_store_n(&agrest, 1, __ATOMIC_RELEASE);
	if (!invoked)
		return ag_finish(NULL);
	if (cdwins(1) == 0)
		return dispatch_async_f(dispatch_get_main_queue(), NULL,
		                        ag_finish);
	mkd_assign(
		(&agobs),
		mkd_addobs(mkd_nc(), NSWindowWillCloseNotification, 0, 0,
		           ^(id n) {
			     id cw = MID(n, "object");
			     if (__atomic_load_n(&agrest, __ATOMIC_ACQUIRE) &&
			         IS(cw, get_ag_cls()) && cdwins_ex(1, cw) == 0)
				     dispatch_async_f(
					     dispatch_get_main_queue(), NULL,
					     ag_finish);
			   })),
		arm_tm(&agtm, 100, ag_finish, NULL);
}
unsigned long
mkd_status_agent_sky_hits(void)
{
	return __atomic_load_n(&ag_sky_hits, __ATOMIC_ACQUIRE);
}
int
mkd_status_agent_ready(void)
{
	return !agret && !scret &&
	       !__atomic_load_n(&agrest, __ATOMIC_ACQUIRE) &&
	       !__atomic_load_n(&ag_coal, __ATOMIC_ACQUIRE) && !awins &&
	       !agobs && !agtm && !ag_sptm && !cmptm && !ag_obs_slot &&
	       !ag_st[0].patched && !ag_st[1].patched && !ag_st[2].patched &&
	       !agh.method && !nch.method && !rscenes && !wh[W_ORD].method &&
	       !wh[W_FNT].method && !wh[W_SF].method && !wh[W_CSZ].method;
}
void *
mkd_status_scene_windows(int *unres)
{
	id scs = mkd_dict(), ws = MID(NSApp, "windows"), w, v, k, g;
	unsigned long i, n = mkd_count(ws);
	if (unres)
		*unres = 0;
	for (i = 0; i < n; i++) {
		if (!mkd_status_scene_window((w = mkd_at(ws, i))))
			continue;
		if (!(k = sckey(w, &v))) {
			if (v && unres)
				*unres = 1;
			continue;
		}
		if (!mkd_status_scene_retired(w) && !scready(v, k))
			continue;
		if (!(g = MSG1(id, scs, "objectForKey:", id, k))) {
			g = mkd_arr();
			mkd_set(scs, k, g);
		}
		mkd_add(g, w);
	}
	return scs;
}
int
mkd_status_scene_press(void *v, int sec)
{
	id t = mkd_status_scene_item(v);
	const char *a = sec ? "accessibilityPerformShowMenu" :
	                      "accessibilityPerformPress";
	return mkd_method(object_getClass(t), a, "B16@0:8", 0) &&
	       MSG_SEL(BOOL, t,
	               sec ? MKD_SEL("accessibilityPerformShowMenu") :
	                     MKD_SEL("accessibilityPerformPress"));
}
