#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <limits.h>
#include <mach-o/dyld.h>
#include <mach-o/getsect.h>
#include <mach-o/loader.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <pthread.h>
#include <ptrauth.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../inject/calls.h"
#include "../objc-hook.h"
#include "../objc.h"
#include "dock-objc.h"
#include "import-page.h"
#include "lifecycle.h"

#define STRIP_MOUSE_MASK 0x098003feu
#define EVQ "v24@0:8q16"
#define EVOO "v32@0:8@16@24"
#define EVOQO "v40@0:8@16q24@32"
#define EVQOO "v40@0:8q16@24@32"
#define EVQO "v32@0:8q16@24"
#define EVPTR "v24@0:8^{_SLSTransaction=}16"

#define FL_SWIFT (ivar_getTypeEncoding(floor_layer)[0] == '\0')
#define TILE_OK(t) \
        ((t) &&    \
         (!mak4_responds((t), "valid") || MSG(unsigned char, (t), "valid")))
#define ORIG(i, fn) ((fn)imp_s[i].original)
#define IVP(iv) ((char *)dock + ivar_getOffset(iv))
#define CACHE(r)                                        \
        do {                                            \
                CGRect _r = (r);                        \
                memcpy(IVP(bar_rect), &_r, sizeof(_r)); \
        } while (0)
#define ADD_T(t, r)                                                       \
        do {                                                              \
                id _t = (t);                                              \
                if (TILE_OK(_t))                                          \
                        MV2(dock, "addTile:forReason:", id, _t, id, (r)); \
        } while (0)
#define BL_TGT(p) ((p) + (((int32_t)(*(p) << 6)) >> 6))
#define BS(s, e, f) { (s), (e), (IMP)(f) }
#define BV(s) { (s), EV, (IMP)bar_void }
#define BO(s) { (s), EO, (IMP)bar_id }

extern void *objc_autoreleasePoolPush(void);
extern void objc_autoreleasePoolPop(void *);

typedef struct {
	id layer;
	const void *witness;
} FloorExistential;
typedef struct {
	unsigned long location, length;
} BarRange;
typedef id (*FloorInit)(int64_t, __attribute__((swift_context)) id)
	__attribute__((swiftcall));

struct hook_spec {
	const char *cls, *sel, *enc;
};
struct hook_state {
	IMP original;
	Method method;
	Class metaclass;
};
struct imp_spec {
	const char *name;
	void *rep;
};
struct imp_state {
	void *original, *saved, **slot;
};
struct switcher_tile_data {
	Psn psn;
	id label, bundle_id, url;
};

static id dock, native_region, switcher_tiles;
static void *empty_region;
static Class floor_cls, window_cls, sep_cls, switcher_tile_cls;
static FloorInit floor_init;
static const void *floor_witness;
static Ivar floor_layer, bar_rect, bar_orientation, bar_window, sw_proc_iv;
static ptrdiff_t switcher_data_off;
static uint32_t (*connection)(void), main_cid, native_mask;
static int (*order_window)(uint32_t, uint32_t, int, uint32_t),
	(*getmask)(uint32_t, uint32_t *),
	(*orderedin)(uint32_t, uint32_t, unsigned char *),
	(*newemptyregion)(void **), (*releaseregion)(void *),
	(*setwindowproperty)(uint32_t, uint32_t, CFStringRef, CFTypeRef);
static void (*readrect)(uint32_t, CGRect *, int *, int *),
	(*trustedforobscuring)(uint32_t, int);
static unsigned char (*asnparts)(CFTypeRef, unsigned int *, unsigned int *);
static CFArrayRef (*runningapps)(int, CFIndex, const void **, const void **);
static CFDictionaryRef (*copyappinfo)(int, CFTypeRef, CFTypeRef);
static const void **applicationtype, **foregroundtype;
static CFStringRef *displaynamekey, *bundlepathkey;
static int captured_mask, active, bar_muted, was_shown, native_reason,
	native_orientation;
static pthread_mutex_t mask_lock = PTHREAD_MUTEX_INITIALIZER;
static unsigned long tiles, regions, rectangles;
static CGRect native_rect;

static id
bar_ivar(Ivar iv)
{
	id v = nil;

	memcpy(&v, IVP(iv), sizeof(v));
	return v;
}

static void
set_bar_ivar(Ivar iv, id v)
{
	memcpy(IVP(iv), &v, sizeof(v));
}

static uint32_t
stripwid(void)
{
	id w = dock ? MID(dock, "window") : nil;

	return w ? MSG(uint32_t, w, "wid") : 0;
}

static void
clear_mask_state(void)
{
	MV(native_region, "release");
	native_region = nil;
	captured_mask = 0;
}

static void
release_empty_region(void)
{
	void *er;

	LK(mask_lock);
	er = empty_region;
	empty_region = NULL;
	UL(mask_lock);
	if (er && releaseregion)
		releaseregion(er);
}

static id
floorlayer(void)
{
	FloorExistential e;

	if (!FL_SWIFT)
		return bar_ivar(floor_layer);
	memcpy(&e, IVP(floor_layer), sizeof(e));
	return e.layer;
}

static void
set_floor_layer(id l)
{
	FloorExistential e;

	if (!FL_SWIFT) {
		set_bar_ivar(floor_layer, l);
		return;
	}
	memcpy(&e, IVP(floor_layer), sizeof(e));
	e.layer = l;
	if (floor_witness)
		e.witness = floor_witness;
	memcpy(IVP(floor_layer), &e, sizeof(e));
}

static id
refuseallocation(id s UN, SEL c UN, void *z UN)
{
	ENT;
	__atomic_add_fetch(&tiles, 1, __ATOMIC_RELAXED);
	LV;
	return nil;
}

static void
installallocation(struct hook_state *hs)
{
	SEL s = sel_registerName("allocWithZone:");

	if (!class_addMethod(hs->metaclass, s, (IMP)refuseallocation,
	                     method_getTypeEncoding(hs->method)))
		method_setImplementation(hs->method, (IMP)refuseallocation);
	hs->method = class_getInstanceMethod(hs->metaclass, s);
}

#define BAR_SKIP (LOAD(bar_muted) && self == dock)
#define BAR_V(name, params, fntype, args)           \
        static void name params                     \
        {                                           \
                IMP o;                              \
                ENT;                                \
                if (!BAR_SKIP && (o = bar_orig(s))) \
                        ((fntype)o) args;           \
                LV;                                 \
        }
#define BAR_R(name, ret, def, params, fntype, args) \
        static ret name params                      \
        {                                           \
                IMP o;                              \
                ret r = (def);                      \
                ENT;                                \
                if (!BAR_SKIP && (o = bar_orig(s))) \
                        r = ((fntype)o)args;        \
                LV;                                 \
                return r;                           \
        }

static IMP bar_orig(SEL);

BAR_V(bar_void, (id self, SEL s), void (*)(id, SEL), (self, s))
BAR_V(bar_v1, (id self, SEL s, uintptr_t a), void (*)(id, SEL, uintptr_t),
      (self, s, a))
BAR_V(bar_v2, (id self, SEL s, uintptr_t a, uintptr_t b),
      void (*)(id, SEL, uintptr_t, uintptr_t), (self, s, a, b))
BAR_V(bar_v2_b, (id self, SEL s, id a, unsigned char b),
      void (*)(id, SEL, id, unsigned char), (self, s, a, b))
BAR_V(bar_v3, (id self, SEL s, uintptr_t a, uintptr_t b, uintptr_t c),
      void (*)(id, SEL, uintptr_t, uintptr_t, uintptr_t), (self, s, a, b, c))
BAR_V(bar_vrect, (id self, SEL s, CGRect r), void (*)(id, SEL, CGRect),
      (self, s, r))
BAR_V(bar_vdd, (id self, SEL s, double a, double b),
      void (*)(id, SEL, double, double), (self, s, a, b))
BAR_R(bar_id, id, nil, (id self, SEL s), id (*)(id, SEL), (self, s))
BAR_R(bar_get_rect, CGRect, CGRectZero, (id self, SEL s), CGRect (*)(id, SEL),
      (self, s))
BAR_R(bar_q_q, uint64_t, a, (id self, SEL s, uint64_t a),
      uint64_t (*)(id, SEL, uint64_t), (self, s, a))

static int
mask_capture(uint32_t mask, void *reg, int has_reg, void **er_out)
{
	id prev = nil;
	int sup;

	if (has_reg)
		MV((id)reg, "retain");
	LK(mask_lock);
	if (has_reg) {
		prev = native_region;
		native_region = (id)reg;
		captured_mask = 1;
	}
	native_mask = mask;
	sup = LOAD(active);
	if (sup)
		__atomic_add_fetch(&regions, 1, __ATOMIC_RELAXED);
	if (er_out) {
		*er_out = sup ? empty_region : NULL;
		if (*er_out)
			CFRetain(*er_out);
	}
	UL(mask_lock);
	MV(prev, "release");
	return sup;
}

static const struct hook_spec hook_specs[] = {
	{ "DOCKFileTile",
	  "initWithDock:psn:url:bookmark:", "@48@0:8@16" EPSN "24@32@40" },
	{ "DOCKProcessTile", "initWithDock:psn:url:bookmark:name:",
	  "@56@0:8@16" EPSN "24@32@40@48" },
	{ "DOCKFolderTile",
	  "initWithDock:plist:GUID:isStatic:differentLocalization:"
	  "anyStaticsEver:regionCodeChanged:systemHiddenChanged:",
	  "@56@0:8@16@24I32B36B40B44B48B52" },
	{ "DOCKURLTile",
	  "initWithDock:url:label:GUID:", "@44@0:8@16@24@32I40" },
	{ "DOCKSpacerTile", "initWithDock:", "@24@0:8@16" },
	{ "DOCKSmartFolderTile", "initWithDock:plist:", "@32@0:8@16@24" },
	{ "DOCKScreenSharingTile", "initWithDock:plist:", "@32@0:8@16@24" },
	{ "DockWindowCopy", "initWithDock:", "@24@0:8@16" },
	{ "TileDragWindow", "initWithFrame:tile:display:press:",
	  "@80@0:8" ERECT "16@48@56{DOCKTilePress=dd}64" }
};

static const struct dock_method_hook bar_specs[] = {
	BV("makeDirty"),
	BS("floorFrame", ERECT "16@0:8", bar_get_rect),
	BS("setFloorFrame:", "v48@0:8" ERECT "16", bar_vrect),
	BS("setFloorOrientation:", EVQ, bar_v1),
	BS("setFloorGlobalSeparatorPosition:recentPosition:", "v32@0:8d16d24",
	   bar_vdd),
	BV("forceFloorLayout"),
	BV("addFloorRecentSeparator"),
	BV("removeFloorRecentSeparator"),
	BV("activateFloor"),
	BV("floorDisplayReconfigured"),
	BV("floorScaleFactorChanged"),
	BV("maximumHDRHeadroomChanged"),
	BV("materialStyleChanged"),
	BV("borderStyleChanged"),
	BS("insertFloorIntoSuperlayer:atIndex:", "v32@0:8@16q24", bar_v2),
	BS("appearanceDidChange:", EVO, bar_v1),
	BS("iconAppearanceDidChange:glassOnlyNeedsToChange:", "v28@0:8@16B24",
	   bar_v2_b),
	BO("trashTile"),
	BO("desktopTile"),
	BO("separatorTile"),
	BO("continuityTile"),
	BO("dummyTile"),
	BS("addTile:forReason:", EVOO, bar_v2),
	BS("insertTile:atIndex:forReason:", EVOQO, bar_v3),
	BS("replaceTileAtIndex:withTile:forReason:", EVQOO, bar_v3),
	BS("moveTileIdenticalTo:toIndex:forReason:", EVOQO, bar_v3),
	BS("removeTileAtIndex:forReason:", EVQO, bar_v2),
	BS("removeTilesAtIndexes:forReason:", EVOO, bar_v2),
	BS("removeTilesIdenticalTo:forReason:", EVOO, bar_v2),
	BS("addRecentSeparatorAtIndexIfNecessary:", "Q24@0:8Q16", bar_q_q),
	BV("updateDigTrackingRects"),
	BV("updateDigTrackingRectsDeferred"),
	BS("showAllWindowsWithTransaction:", EVPTR, bar_v1),
	BS("showAllWindowsIfNecessaryWithTransaction:", EVPTR, bar_v1)
};

static const char *const bar_getters[] = { "window",
                                           "windowCopy",
                                           "tileDragWindow",
                                           "display",
                                           "space",
                                           "backgroundEventsController",
                                           "labelLayer",
                                           "writeTimer",
                                           "tiles",
                                           "tilesToDelete",
                                           "freeTiles",
                                           "miniWindowTiles",
                                           "recentSeparatorTile" };

static const char *const tile_setters[] = {
	"setTrashTile:",          "setDesktopTile:",
	"setSeparatorTile:",      "setContinuityTile:",
	"setDummyTile:",          "setRecentSeparatorTile:",
	"setMenuTile:",           "setRollTile:",
	"setCurrentDraggedTile:", "setCurrentSprungTile:",
	"setCurrentOverTile:",    "setPressScaleTile:",
	"setExternalFishTile:",   "setAppsDockletTile:"
};

enum {
	SW_TILES = 0,
	SW_SHOW,
	SW_KEY,
	SW_ACT,
	NSW_HOOKS
};

#define NHOOKS (sizeof(hook_specs) / sizeof(*hook_specs))
#define NBAR_HOOKS (sizeof(bar_specs) / sizeof(*bar_specs))
#define NIMPORTS 4
#define NGETTERS (sizeof(bar_getters) / sizeof(*bar_getters))
#define NSETTERS (sizeof(tile_setters) / sizeof(*tile_setters))

static struct hook_state hook_s[NHOOKS];
static struct mak4_hook bar_s[NBAR_HOOKS], sw_hooks[NSW_HOOKS];
static Method bar_ms[NBAR_HOOKS], sw_ms[NSW_HOOKS];
static struct imp_state imp_s[NIMPORTS];

#define IMP_RET(expr)       \
        do {                \
                int r;      \
                ENT;        \
                r = (expr); \
                LV;         \
                return r;   \
        } while (0)

static int
maskregion(uint32_t cid, uint32_t m, void *reg)
{
	void *er = NULL;
	int r;

	ENT;
	if (cid == main_cid && mask_capture(m, reg, 1, &er)) {
		r = ORIG(0, int (*)(uint32_t, uint32_t, void *))(
			cid, m & ~STRIP_MOUSE_MASK, er);
		if (er)
			CFRelease(er);
	} else {
		r = ORIG(0, int (*)(uint32_t, uint32_t, void *))(cid, m, reg);
	}
	LV;
	return r;
}

static int
maskonly(uint32_t cid, uint32_t m)
{
	IMP_RET(ORIG(1, int (*)(uint32_t, uint32_t))(
		cid, (cid == main_cid && mask_capture(m, NULL, 0, NULL)) ?
			     (m & ~STRIP_MOUSE_MASK) :
			     m));
}

static int
publishrect(uint32_t cid, CGRect r, int reason, int ori)
{
	int rc = 0;

	ENT;
	if (LOAD(active) && cid == main_cid) {
		__atomic_add_fetch(&rectangles, 1, __ATOMIC_RELAXED);
		LK(mask_lock);
		native_rect = r;
		native_reason = reason;
		native_orientation = ori;
		UL(mask_lock);
		CACHE(CGRectZero);
	} else {
		rc = ORIG(2, int (*)(uint32_t, CGRect, int, int))(cid, r,
		                                                  reason, ori);
	}
	LV;
	return rc;
}

static int
broadcast(uint32_t code, const void *d, uint32_t sz)
{
	IMP_RET((LOAD(active) && code == 0x4b1) ?
	                0 :
	                ORIG(3, int (*)(uint32_t, const void *, uint32_t))(
				code, d, sz));
}

static const struct imp_spec imp_specs[NIMPORTS] = {
	{ "CGSSetBackgroundEventMaskAndShape", (void *)maskregion },
	{ "CGSSetBackgroundEventMask", (void *)maskonly },
	{ "SLSSetDockRectWithOrientation", (void *)publishrect },
	{ "CGSPostBroadcastNotification", (void *)broadcast }
};

static IMP
bar_orig(SEL sel)
{
	return dock_hook_orig(bar_s, NBAR_HOOKS, sel);
}

static uintptr_t
decode_adrp(const uint32_t *ins)
{
	uint32_t w = *ins;
	int64_t lo = (w >> 29) & 3, hi = (int32_t)(w << 8) >> 13;

	return ((uintptr_t)ins & ~(uintptr_t)0xfffu) +
	       (uintptr_t)(((hi << 2) | lo) << 12);
}

static FloorInit
decode_floor_init(const uint32_t *th, const uint32_t *lo, const uint32_t *hi,
                  ptrdiff_t foff, const void *wit)
{
	const void *str = ptrauth_strip((void *)wit, ptrauth_key_asda);
	unsigned i, j;

	if (!th || th < lo || th >= hi)
		return NULL;
	for (i = 0; i < 64 && th + i < hi; i++) {
		uint32_t w = th[i];
		const uint32_t *bd;

		if (w == 0xd65f03c0u || w == 0xd65f0fffu)
			break;
		if ((w & 0xfc000000u) != 0x94000000u)
			continue;
		bd = BL_TGT(&th[i]);
		if (bd < lo || bd + 7 > hi)
			continue;
		for (j = 0; j < 1024 && bd + j + 7 <= hi; j++) {
			const uint32_t *p = bd + j, *tgt;
			ptrdiff_t goff;

			if ((p[0] & 0xfc000000u) != 0x94000000u ||
			    (p[1] & 0x9f00001fu) != 0x90000008u ||
			    (p[2] & 0xffc003ffu) != 0xf9400108u ||
			    (p[3] & 0xfffffc1fu) != 0x8b080009u ||
			    (p[4] & 0x9f00001fu) != 0x90000008u ||
			    (p[5] & 0xffc003ffu) != 0x91000108u ||
			    p[6] != 0xa9002120u)
				continue;
			memcpy(&goff,
			       (const void *)(decode_adrp(&p[1]) +
			                      (((p[2] >> 10) & 0xfffu) << 3)),
			       sizeof(goff));
			if (goff != foff ||
			    (const void *)(decode_adrp(&p[4]) +
			                   ((p[5] >> 10) & 0xfffu)) != str)
				continue;
			tgt = BL_TGT(&p[0]);
			if (tgt >= lo && tgt < hi)
				return (FloorInit)ptrauth_sign_unauthenticated(
					(void *)tgt, ptrauth_key_asia, 0);
		}
	}
	return NULL;
}

static FloorInit
resolve_floor_init(Class cls)
{
	Method m = dock_method(cls,
	                       "initWithEnvironment:spaces:"
	                       "processUIModeManager:minimizedWindowList:",
	                       "@48@0:8@16@24@32@40");
	unsigned long sz = 0;
	const uint8_t *txt;
	FloorExistential e;

	if (!m)
		return NULL;
	txt = getsectiondata(
		(const struct mach_header_64 *)_dyld_get_image_header(0),
		"__TEXT", "__text", &sz);
	if (!txt || sz < sizeof(uint32_t) * 7)
		return NULL;
	memcpy(&e, IVP(floor_layer), sizeof(e));
	if (!e.witness)
		return NULL;
	floor_witness = e.witness;
	return decode_floor_init(
		ptrauth_strip((void *)method_getImplementation(m),
		              ptrauth_key_asia),
		(const uint32_t *)txt, (const uint32_t *)(txt + (sz & ~3UL)),
		ivar_getOffset(floor_layer), floor_witness);
}

Method
dock_method(Class cls, const char *sel, const char *enc)
{
	return mak4_method(cls, sel, enc, 0);
}

id
dock_bar_retain(void)
{
	Class tc = objc_getClass("DOCKInstallTransaction"),
	      bc = objc_getClass("DockBar"),
	      hc = objc_getClass("DockAnimationThread");
	id sn, rows, r, num, t, b = nil;
	unsigned long n, i;

	if (!dock_method(tc, "dockContents", EO) ||
	    !dock_method(tc, "tileForIdentifer:", "@20@0:8i16") ||
	    !dock_method(bc, "animationThread", EO) ||
	    !dock_method(hc, "delegate", EO))
		return nil;
	sn = MID(tc, "new");
	rows = MID(sn, "dockContents");
	for (i = 0, n = mak4_count(rows); i < n; i++) {
		r = mak4_at(rows, i);
		if (!(num = mak4_get(r, "id")))
			continue;
		t = MSG1(id, sn, "tileForIdentifer:", int,
		         MSG(int, num, "intValue"));
		if (!dock_method(object_getClass(t), "dock", EO))
			continue;
		b = MID(t, "dock");
		if (object_getClass(b) == bc &&
		    MID(MID(b, "animationThread"), "delegate") == b) {
			MV(b, "retain");
			break;
		}
		b = nil;
	}
	MV(sn, "release");
	return b;
}

static struct switcher_tile_data *
sw_data(id self)
{
	return (struct switcher_tile_data *)((char *)self + switcher_data_off);
}

#define SW_GET(nm, ret, expr)               \
        static ret nm(id self UN, SEL c UN) \
        {                                   \
                return (expr);              \
        }

SW_GET(sw_tile_psn, Psn *, &sw_data(self)->psn)
SW_GET(sw_tile_label, id, sw_data(self)->label)
SW_GET(sw_tile_bid, id, sw_data(self)->bundle_id)
SW_GET(sw_tile_progress, float, -1.0f)
SW_GET(sw_tile_str, int64_t, 0)
SW_GET(sw_tile_expose, unsigned char, 1)

static id
sw_alloc_init(Class c, const char *sel, id arg)
{
	id o;

	if (!arg || !c)
		return nil;
	o = MID((id)c, "alloc");
	if (mak4_responds(o, sel))
		return MSG1(id, o, sel, id, arg);
	MV(o, "release");
	return nil;
}

static id
sw_tile_image(id self, SEL c UN, unsigned char *uses_glass, id *filter)
{
	struct switcher_tile_data *d = sw_data(self);
	Class ic = objc_getClass("ISIcon"),
	      dc = objc_getClass("ISImageDescriptor");
	id icon, desc = nil, img = nil;
	CGImageRef cg = NULL;
	CGSize sz = { 128.0, 128.0 };

	if (uses_glass)
		*uses_glass = 0;
	if (filter)
		*filter = nil;
	if (!ic || !dc)
		return nil;
	if (!(icon = sw_alloc_init(ic, "initWithURL:", d->url)) &&
	    !(icon = sw_alloc_init(ic,
	                           "initWithBundleIdentifier:", d->bundle_id)))
		return nil;
	desc = MID((id)dc, "alloc");
	if (mak4_responds(desc, "initWithSize:scale:"))
		desc = MSG2(id, desc, "initWithSize:scale:", CGSize, sz,
		            double, 2.0);
	else {
		MV(desc, "release");
		desc = nil;
	}
	if (desc && mak4_responds(icon, "prepareImageForDescriptor:"))
		img = MSG1(id, icon, "prepareImageForDescriptor:", id, desc);
	if (img && mak4_responds(img, "CGImage"))
		cg = MSG(CGImageRef, img, "CGImage");
	if (cg)
		cg = (CGImageRef)CFAutorelease(CGImageRetain(cg));
	MV(desc, "release");
	MV(icon, "release");
	return (id)cg;
}

static void
sw_tile_dealloc(id self, SEL c)
{
	struct switcher_tile_data *d = sw_data(self);
	struct objc_super sup = { self, objc_getClass("NSObject") };

	MV(d->label, "release");
	MV(d->bundle_id, "release");
	if (d->url)
		CFRelease((CFTypeRef)d->url);
	d->label = d->bundle_id = d->url = nil;
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&sup, c);
}

static void
unregister_switcher_tile(void)
{
	if (!switcher_tile_cls)
		return;
	objc_disposeClassPair(switcher_tile_cls);
	switcher_tile_cls = Nil;
	switcher_data_off = 0;
}

static int
register_switcher_tile(void)
{
	Class base = objc_getClass("NSObject"), tc = objc_getClass("Tile"),
	      cls, prev;
	Ivar liv = tc ? class_getInstanceVariable(tc, "_layer") : NULL, dv;
	size_t end = liv ? (size_t)ivar_getOffset(liv) + sizeof(id) : 0,
	       pad = end > 0x68 ? end - sizeof(id) : 0x60;
	char penc[16];
	unsigned i;
	struct dock_method_hook ms[8] = {
		{ "psn", "^" EPSN "16@0:8", (IMP)sw_tile_psn },
		{ "label", EO, (IMP)sw_tile_label },
		{ "bundleIdentifier", EO, (IMP)sw_tile_bid },
		{ "progress", "f16@0:8", (IMP)sw_tile_progress },
		{ "screenTimeRestriction", "q16@0:8", (IMP)sw_tile_str },
		{ "supportsExpose", "B16@0:8", (IMP)sw_tile_expose },
		{ "getImage:glassCompositingFilter:", "@32@0:8^B16^@24",
		  (IMP)sw_tile_image },
		{ "dealloc", EV, (IMP)sw_tile_dealloc }
	};

	if ((prev = objc_getClass("MAK4SwitcherTile")))
		objc_disposeClassPair(prev);
	switcher_tile_cls = Nil;
	if (!base ||
	    !(cls = objc_allocateClassPair(base, "MAK4SwitcherTile", 0)))
		return -1;
	snprintf(penc, sizeof(penc), "[%zuc]", pad);
	if (!class_addIvar(cls, "_pad", pad, 3, penc) ||
	    !class_addIvar(cls, "_data", sizeof(struct switcher_tile_data), 3,
	                   "{?=II@@@}"))
		goto fail;
	for (i = 0; i < 8; i++)
		if (!class_addMethod(cls, sel_registerName(ms[i].sel),
		                     ms[i].rep, ms[i].enc))
			goto fail;
	objc_registerClassPair(cls);
	dv = class_getInstanceVariable(cls, "_data");
	switcher_data_off = dv ? ivar_getOffset(dv) : 0;
	if (!dv || (size_t)switcher_data_off < pad + sizeof(id)) {
		objc_disposeClassPair(cls);
		return -1;
	}
	switcher_tile_cls = cls;
	return 0;
fail:
	objc_disposeClassPair(cls);
	return -1;
}

static id
sw_str(CFDictionaryRef info, CFStringRef key)
{
	CFTypeRef v;

	if (!info || !key)
		return nil;
	v = CFDictionaryGetValue(info, key);
	return v && CFGetTypeID(v) == CFStringGetTypeID() ? (id)CFRetain(v) :
	                                                    nil;
}

static id
build_switcher_tiles(id as)
{
	id procs, arr;
	unsigned long i, n;

	if (!as || !sw_proc_iv || !switcher_tile_cls)
		return nil;
	procs = object_getIvar(as, sw_proc_iv);
	if (!(n = mak4_count(procs)) ||
	    !(arr = MSG1(id, CLS("NSMutableArray"),
	                 "arrayWithCapacity:", unsigned long, n)))
		return nil;
	for (i = 0; i < n; i++) {
		CFTypeRef asn = (CFTypeRef)mak4_at(procs, i), p;
		CFDictionaryRef info;
		Psn psn;
		id t;
		struct switcher_tile_data *d;

		if (!asn || !asnparts(asn, &psn.high, &psn.low) ||
		    !(t = class_createInstance(switcher_tile_cls, 0)))
			continue;
		d = sw_data(t);
		d->psn = psn;
		if ((info = copyappinfo ? copyappinfo(-2, asn, NULL) : NULL)) {
			d->label = sw_str(
				info, displaynamekey ? *displaynamekey : NULL);
			if (!d->label)
				d->label = sw_str(info, kCFBundleNameKey);
			d->bundle_id = sw_str(info, kCFBundleIdentifierKey);
			p = bundlepathkey && *bundlepathkey ?
			            CFDictionaryGetValue(info,
			                                 *bundlepathkey) :
			            NULL;
			if (p && CFGetTypeID(p) == CFStringGetTypeID())
				d->url = (id)CFURLCreateWithFileSystemPath(
					NULL, (CFStringRef)p,
					kCFURLPOSIXPathStyle, 1);
			CFRelease(info);
		}
		MV1(arr, "addObject:", id, t);
		MV(t, "release");
	}
	return mak4_count(arr) ? arr : nil;
}

static id
bar_tiles(id self, SEL s)
{
	id arr = nil;
	IMP o = sw_hooks[SW_TILES].original;

	ENT;
	if (self == dock && LOAD(active) && pthread_main_np() &&
	    switcher_tiles)
		arr = switcher_tiles;
	else if (o)
		arr = ((id (*)(id, SEL))o)(self, s);
	LV;
	return arr;
}

static void *
sw_enter(id self, id *prev)
{
	void *pool;

	*prev = switcher_tiles;
	if (!LOAD(active) || !pthread_main_np())
		return NULL;
	pool = objc_autoreleasePoolPush();
	if (!*prev)
		switcher_tiles = build_switcher_tiles(self);
	return pool;
}

static void
sw_leave(void *pool, id prev)
{
	if (!pool)
		return;
	switcher_tiles = prev;
	objc_autoreleasePoolPop(pool);
}

#define SW_HOOK(nm, idx, params, fn, args)      \
        static void nm params                   \
        {                                       \
                id prev;                        \
                void *pool;                     \
                IMP o = sw_hooks[idx].original; \
                                                \
                ENT;                            \
                pool = sw_enter(self, &prev);   \
                if (o)                          \
                        ((fn)o) args;           \
                sw_leave(pool, prev);           \
                LV;                             \
        }

SW_HOOK(sw_show, SW_SHOW, (id self, SEL s, unsigned char anim),
        void (*)(id, SEL, unsigned char), (self, s, anim))
SW_HOOK(sw_key, SW_KEY, (id self, SEL s, id list, id ev),
        void (*)(id, SEL, id, id), (self, s, list, ev))
SW_HOOK(sw_act, SW_ACT, (id self, SEL s), void (*)(id, SEL), (self, s))

static const struct dock_method_hook sw_specs[NSW_HOOKS] = {
	BS("tiles", EO, bar_tiles), BS("show:", EVB, sw_show),
	BS("bezelIconList:handleKeyboardEvent:", EVOO, sw_key),
	BS("_performAction", EV, sw_act)
};

static int
switcher_prepare(Class cls, const char **err)
{
	Class ac = objc_getClass("ASAppSwitcher");
	const char *e, *miss;

	sw_ms[SW_TILES] = mak4_method(cls, sw_specs[SW_TILES].sel,
	                              sw_specs[SW_TILES].enc, 0);
	if (!sw_ms[SW_TILES])
		F("DockBar tiles method unavailable");
	sw_proc_iv = ac ? class_getInstanceVariable(ac, "_processes") : NULL;
	e = sw_proc_iv ? ivar_getTypeEncoding(sw_proc_iv) : NULL;
	if (!ac || !e || e[0] != '@')
		F("Dock switcher contract unavailable");
	if ((miss = dock_methods(ac, sw_specs + 1, NSW_HOOKS - 1, sw_ms + 1)))
		F(miss);
	if (register_switcher_tile())
		F("Cannot register Dock switcher tile");
	return 0;
}

static int
prepare_methods(Class cls, const char **err)
{
	static const struct {
		unsigned c;
		const char *sel, *enc;
	} rq[20] = { { 0, "setWindowCopy:", EVO },
	             { 0, "setTileDragWindow:", EVO },
	             { 0, "setWriteTimer:", EVO },
	             { 0, "fTileGUIDS", "^{__CFSet=}16@0:8" },
	             { 0, "setFBarWindowShown:", EVB },
	             { 0, "setFBarWindowNeedsToBeShown:", EVB },
	             { 0, "showRecents", "B16@0:8" },
	             { 0, "showRecentCount", "q16@0:8" },
	             { 0,
		       "createAppTileFromPlist:isStatic:differentLocalization:"
		       "anyStaticsEver:regionCodeChanged:systemHiddenChanged:",
		       "@44@0:8@16B24B28B32B36B40" },
	             { 0,
		       "createOtherTileFromPlist:isStatic:"
		       "differentLocalization:anyStaticsEver:",
		       "@36@0:8@16B24B28B32" },
	             { 0,
		       "addProcessForASN:separatorIndex:updateDirect:atLaunch:"
		       "isLocked:",
		       "Q44@0:8@16Q24B32B36B40" },
	             { 1, "wid", "I16@0:8" },
	             { 1, "layer", EO },
	             { 1, "initWithFrame:connection:display:tags:level:",
		       "@68@0:8" ERECT "16I48I52Q56i64" },
	             { 2, "screenBoundsIncludingMenuBar", ERECT "16@0:8" },
	             { 2, "identifier", "I16@0:8" },
	             { 3, "addWindow:usingConnection:", "v24@0:8I16I20" },
	             { 3, "show", EV },
	             { 4, "initWithDock:", "@24@0:8@16" },
	             { 5, "setMaskWithCachedShape:", "v20@0:8I16" } };
	Class tg[6];
	const char *miss;
	unsigned i;

	tg[0] = cls;
	tg[1] = window_cls;
	tg[2] = object_getClass(MID(dock, "display"));
	tg[3] = object_getClass(MID(dock, "space"));
	tg[4] = sep_cls;
	tg[5] = objc_getClass("BackgroundEventsController");
	if ((miss = dock_methods(cls, bar_specs, NBAR_HOOKS, bar_ms)))
		F(miss);
	for (i = 0; i < NGETTERS; i++)
		if (!mak4_method(cls, bar_getters[i], EO, 0))
			F("DockBar method unavailable");
	for (i = 0; i < NSETTERS; i++)
		if (!mak4_method(cls, tile_setters[i], EVO, 0))
			F("DockBar method unavailable");
	for (i = 0; i < 20; i++)
		if (!mak4_method(tg[rq[i].c], rq[i].sel, rq[i].enc, 0))
			F("DockBar method unavailable");
	return switcher_prepare(cls, err);
}

static int
prepare(const char **err)
{
	static const struct {
		const char *n;
		void *dst;
		int req;
	} syms[16] = {
		{ "CGSMainConnectionID", &connection, 1 },
		{ "CGSOrderWindow", &order_window, 1 },
		{ "CGSGetBackgroundEventMask", &getmask, 1 },
		{ "CGSWindowIsOrderedIn", &orderedin, 1 },
		{ "CGSNewEmptyRegion", &newemptyregion, 1 },
		{ "CGSReleaseRegion", &releaseregion, 1 },
		{ "SLSGetDockRectWithOrientation", &readrect, 1 },
		{ "_LSCopyMatchingApplicationsWithItems", &runningapps, 1 },
		{ "_LSASNExtractHighAndLowParts", &asnparts, 1 },
		{ "_kLSApplicationTypeKey", &applicationtype, 1 },
		{ "_kLSApplicationForegroundTypeKey", &foregroundtype, 1 },
		{ "_LSCopyApplicationInformation", &copyappinfo, 0 },
		{ "_kLSDisplayNameKey", &displaynamekey, 0 },
		{ "_kLSBundlePathKey", &bundlepathkey, 0 },
		{ "SLSWindowSetTrustedForObscuring", &trustedforobscuring, 0 },
		{ "CGSSetWindowProperty", &setwindowproperty, 0 }
	};
	static const struct {
		const char *n, *e;
		size_t pfx;
		Ivar *out;
	} ivs[4] = { { "floorLayer", "@", 0, &floor_layer },
	             { "fLastBarRect", "{CGRect=", 8, &bar_rect },
	             { "barOrientation", "q", 0, &bar_orientation },
	             { "window", "@", 1, &bar_window } };
	Class cls = object_getClass(dock), cal = objc_getClass("CALayer");
	id fl;
	unsigned i;

	for (i = 0; i < NHOOKS; i++) {
		Class hc = objc_getClass(hook_specs[i].cls);

		if (!mak4_method(hc, hook_specs[i].sel, hook_specs[i].enc, 0))
			F(hook_specs[i].sel);
		hook_s[i].metaclass = object_getClass((id)hc);
		hook_s[i].method = class_getClassMethod(
			hc, sel_registerName("allocWithZone:"));
		if (!hook_s[i].method ||
		    strcmp(method_getTypeEncoding(hook_s[i].method),
		           "@24@0:8^{_NSZone=}16"))
			F("Dock allocator unavailable");
		hook_s[i].original =
			method_getImplementation(hook_s[i].method);
	}
	for (i = 0; i < 4; i++) {
		Ivar iv = class_getInstanceVariable(cls, ivs[i].n);
		const char *e = iv ? ivar_getTypeEncoding(iv) : NULL;

		if (!e || (i ? (ivs[i].pfx ? strncmp(e, ivs[i].e, ivs[i].pfx) :
		                             strcmp(e, ivs[i].e)) :
		               (e[0] != '@' && e[0] != '\0')))
			F("Dock window contract unavailable");
		*ivs[i].out = iv;
	}
	window_cls = objc_getClass("WALayerKitWindow");
	sep_cls = objc_getClass("DOCKSeparatorTile");
	fl = floorlayer();
	floor_cls = object_getClass(fl);
	if (!window_cls || !sep_cls || !fl ||
	    (cal && !MSG1(BOOL, fl, "isKindOfClass:", Class, cal)) ||
	    !MSG1(BOOL, bar_ivar(bar_window), "isKindOfClass:", Class,
	          window_cls) ||
	    !stripwid())
		F("Dock window contract unavailable");
	floor_init = NULL;
	floor_witness = NULL;
	if (FL_SWIFT && !(floor_init = resolve_floor_init(cls)))
		F("ModernFloorLayer init unavailable");
	for (i = 0; i < NIMPORTS; i++) {
		imp_s[i].original = dlsym(RTLD_DEFAULT, imp_specs[i].name);
		if (!imp_s[i].original ||
		    !(imp_s[i].slot =
		              import_page_find_slot(imp_s[i].original)))
			F("Dock import unavailable");
		imp_s[i].saved = *imp_s[i].slot;
	}
	for (i = 0; i < 16; i++) {
		void *p = dlsym(RTLD_DEFAULT, syms[i].n);

		memcpy(syms[i].dst, &p, sizeof(p));
		if (syms[i].req && !p)
			F("Dock restore symbol unavailable");
	}
	return prepare_methods(cls, err);
}

static int
array_contains_identical(id arr, id needle)
{
	unsigned long i, n = mak4_count(arr);

	for (i = 0; needle && i < n; i++)
		if (mak4_at(arr, i) == needle)
			return 1;
	return 0;
}

static int
hastile(id contents, CFTypeRef app)
{
	Psn psn, *cand;
	unsigned long n = mak4_count(contents), i;

	asnparts(app, &psn.high, &psn.low);
	for (i = 0; i < n; i++) {
		id t = mak4_at(contents, i);

		if (mak4_responds(t, "psn") && (cand = MSG(Psn *, t, "psn")) &&
		    cand->high == psn.high && cand->low == psn.low)
			return 1;
	}
	return 0;
}

static void
restoreapps(void)
{
	CFArrayRef apps = runningapps(-2, 1, applicationtype, foregroundtype);
	id contents, sep;
	unsigned long sep_i, cnt;
	CFIndex i, n;
	SEL s = sel_registerName("addProcessForASN:separatorIndex:"
	                         "updateDirect:atLaunch:isLocked:");
	unsigned long long (*add)(id, SEL, CFTypeRef, unsigned long long,
	                          unsigned char, unsigned char, unsigned char);

	if (!apps)
		return;
	contents = MID(dock, "tiles");
	cnt = mak4_count(contents);
	sep = MID(dock, "separatorTile");
	for (sep_i = 0; sep_i < cnt; sep_i++)
		if (mak4_at(contents, sep_i) == sep)
			break;
	add = (void *)objc_msgSend;
	for (i = 0, n = CFArrayGetCount(apps); i < n; i++) {
		CFTypeRef app = CFArrayGetValueAtIndex(apps, i);

		if (!hastile(contents, app))
			sep_i = (unsigned long)add(dock, s, app, sep_i, 0, 1,
			                           0);
	}
	CFRelease(apps);
}

static void
dispose_tiles(void)
{
	id cur = MID(dock, "tiles"), mini = MID(dock, "miniWindowTiles");
	id snap = cur ? MID(cur, "copy") : nil, lbl;
	unsigned long n = mak4_count(snap), i;
	Class ic = objc_getClass("NSIndexSet");
	CFTypeRef guids;

	for (i = 0; i < n; i++) {
		id t = mak4_at(snap, i);

		if (!array_contains_identical(mini, t) &&
		    mak4_responds(t, "willBeRemovedFromDock"))
			MV(t, "willBeRemovedFromDock");
		if (mak4_responds(t, "removeLayer"))
			MV(t, "removeLayer");
	}
	if (n && ic &&
	    class_respondsToSelector(
		    object_getClass((id)ic),
		    sel_registerName("indexSetWithIndexesInRange:"))) {
		id idx = ((id (*)(id, SEL, BarRange))objc_msgSend)(
			(id)ic,
			sel_registerName("indexSetWithIndexesInRange:"),
			(BarRange){ 0, n });

		MV2(dock, "removeTilesAtIndexes:forReason:", id, idx, id,
		    STR("mak4-retire"));
	}
	MV(snap, "release");
	MV(MID(dock, "tilesToDelete"), "removeAllObjects");
	MV(MID(dock, "freeTiles"), "removeAllObjects");
	guids = MSG(CFTypeRef, dock, "fTileGUIDS");
	if (guids && CFGetTypeID(guids) == CFSetGetTypeID())
		CFSetRemoveAllValues((CFMutableSetRef)guids);
	lbl = MID(dock, "labelLayer");
	if (mak4_responds(lbl, "detach"))
		MV(lbl, "detach");
	for (i = 0; i < NSETTERS; i++)
		MV1(dock, tile_setters[i], id, nil);
}

static void
dispose_native(void)
{
	id tmr = MID(dock, "writeTimer"), fl, w;
	Class tx;
	unsigned i;

	if (tmr) {
		dispatch_source_cancel((dispatch_source_t)tmr);
		MV1(dock, "setWriteTimer:", id, nil);
	}
	STORE(bar_muted, 1);
	mak4_hook_install(&bar_s[0], bar_ms[0], bar_specs[0].rep);
	dispose_tiles();
	dock_hooks_set(bar_s + 1, bar_ms + 1, bar_specs + 1, NBAR_HOOKS - 1,
	               1);
	switcher_tiles = nil;
	dock_hooks_set(sw_hooks, sw_ms, sw_specs, NSW_HOOKS, 1);
	for (i = 0; i < NHOOKS; i++)
		installallocation(&hook_s[i]);
	STORE(active, 1);
	tx = dock_tx(Nil, 0);
	if ((fl = floorlayer())) {
		MV(fl, "removeFromSuperlayer");
		set_floor_layer(nil);
		MV(fl, "release");
	}
	MV1(dock, "setWindowCopy:", id, nil);
	MV1(dock, "setTileDragWindow:", id, nil);
	if ((w = bar_ivar(bar_window))) {
		order_window(main_cid, MSG(uint32_t, w, "wid"), 0, 0);
		set_bar_ivar(bar_window, nil);
		MV(w, "release");
	}
	MV1(dock, "setFBarWindowShown:", unsigned char, 0);
	MV1(dock, "setFBarWindowNeedsToBeShown:", unsigned char, 0);
	CACHE(CGRectZero);
	if (tx)
		dock_tx(tx, 1);
}

static void
restore_pref_tiles(CFStringRef key, int mode, id reason)
{
	CFPropertyListRef list =
		CFPreferencesCopyAppValue(key, CFSTR("com.apple.dock"));
	CFIndex lim, i;
	int sep_added = 0;
	id (*mk_app)(id, SEL, id, unsigned char, unsigned char, unsigned char,
	             unsigned char, unsigned char) = (void *)objc_msgSend;
	id (*mk_oth)(id, SEL, id, unsigned char, unsigned char,
	             unsigned char) = (void *)objc_msgSend;
	SEL sa = sel_registerName(
		"createAppTileFromPlist:isStatic:differentLocalization:"
		"anyStaticsEver:regionCodeChanged:systemHiddenChanged:");
	SEL so = sel_registerName(
		"createOtherTileFromPlist:isStatic:differentLocalization:"
		"anyStaticsEver:");

	if (!list || CFGetTypeID(list) != CFArrayGetTypeID()) {
		if (list)
			CFRelease(list);
		return;
	}
	lim = CFArrayGetCount((CFArrayRef)list);
	if (mode == 1) {
		int64_t mx = MSG(int64_t, dock, "showRecentCount");

		if (mx > 0 && mx < lim)
			lim = (CFIndex)mx;
	}
	for (i = 0; i < lim; i++) {
		CFTypeRef item = CFArrayGetValueAtIndex((CFArrayRef)list, i);
		id t;

		if (!item || CFGetTypeID(item) != CFDictionaryGetTypeID())
			continue;
		if (mode == 2) {
			ADD_T(mk_oth(dock, so, (id)item, 0, 0, 0), reason);
			continue;
		}
		t = mk_app(dock, sa, (id)item, 0, 0, 0, 0, 0);
		if (!TILE_OK(t))
			continue;
		if (mode == 1 && !sep_added) {
			id sp = MID(dock, "recentSeparatorTile");

			if (!sp &&
			    (sp = MSG1(id,
			               MSG1(id, (id)sep_cls,
			                    "allocWithZone:", void *, NULL),
			               "initWithDock:", id, dock))) {
				MV1(dock, "setRecentSeparatorTile:", id, sp);
				MV(sp, "release");
			}
			ADD_T(MID(dock, "recentSeparatorTile"), reason);
			MV(dock, "addFloorRecentSeparator");
			sep_added = 1;
		}
		if (mode == 1 && mak4_responds(t, "setIsRecent:"))
			MV1(t, "setIsRecent:", unsigned char, 1);
		MV2(dock, "addTile:forReason:", id, t, id, reason);
	}
	CFRelease(list);
}

static void
restore_tiles(void)
{
	id reason = STR("mak4-restore"), mini, cur;
	unsigned long n, i;

	ADD_T(MID(dock, "desktopTile"), reason);
	restore_pref_tiles(CFSTR("persistent-apps"), 0, reason);
	if (MSG(unsigned char, dock, "showRecents"))
		restore_pref_tiles(CFSTR("recent-apps"), 1, reason);
	ADD_T(MID(dock, "separatorTile"), reason);
	restore_pref_tiles(CFSTR("persistent-others"), 2, reason);
	mini = MID(dock, "miniWindowTiles");
	cur = MID(dock, "tiles");
	for (i = 0, n = mak4_count(mini); i < n; i++) {
		id t = mak4_at(mini, i);

		if (!array_contains_identical(cur, t))
			MV2(dock, "addTile:forReason:", id, t, id, reason);
	}
	ADD_T(MID(dock, "trashTile"), reason);
	restoreapps();
}

static id
recreate_window(uint32_t cid)
{
	id d = MID(dock, "display"), layer, sp;
	CGRect fr = MSG(CGRect, d, "screenBoundsIncludingMenuBar");
	uint32_t did = MSG(uint32_t, d, "identifier"), wid;
	id w = ((id (*)(id, SEL, CGRect, uint32_t, uint32_t, uint64_t,
	                int))objc_msgSend)(
		MSG1(id, (id)window_cls, "allocWithZone:", void *, NULL),
		sel_registerName(
			"initWithFrame:connection:display:tags:level:"),
		fr, cid, did, 0x20000000000ULL, 0x14);

	if (!w)
		return nil;
	set_bar_ivar(bar_window, w);
	layer = MID(w, "layer");
	if (mak4_responds(layer, "setAllowsGroupBlending:"))
		MV1(layer, "setAllowsGroupBlending:", unsigned char, 0);
	wid = MSG(uint32_t, w, "wid");
	if (wid && trustedforobscuring)
		trustedforobscuring(wid, 1);
	if (wid && setwindowproperty)
		setwindowproperty(cid, wid, CFSTR("kCGSWindowTitle"),
		                  CFSTR("Dock"));
	if ((sp = MID(dock, "space")) && wid) {
		MV2(sp, "addWindow:usingConnection:", uint32_t, wid, uint32_t,
		    cid);
		MV(sp, "show");
	}
	return w;
}

static void
recreate_floor(id w, int ori)
{
	id f = FL_SWIFT ?
	               (floor_init ? floor_init((int64_t)ori,
	                                        MSG1(id, (id)floor_cls,
	                                             "allocWithZone:", void *,
	                                             NULL)) :
	                             nil) :
	               MID((id)floor_cls, "new");

	if (!f)
		return;
	set_floor_layer(f);
	MV2(dock, "insertFloorIntoSuperlayer:atIndex:", id, MID(w, "layer"),
	    int64_t, 0);
	MV(dock, "activateFloor");
	MV1(dock, "setFloorOrientation:", int64_t, (int64_t)ori);
}

static void
restore_native(int ori)
{
	unsigned i;
	Class tx;
	id w;

	for (i = 0; i < NHOOKS; i++)
		method_setImplementation(hook_s[i].method, hook_s[i].original);
	switcher_tiles = nil;
	dock_hooks_set(sw_hooks, NULL, NULL, NSW_HOOKS, 0);
	dock_hooks_set(bar_s + 1, NULL, NULL, NBAR_HOOKS - 1, 0);
	tx = dock_tx(Nil, 0);
	if ((w = recreate_window(main_cid)))
		recreate_floor(w, ori);
	restore_tiles();
	mak4_hook_remove(&bar_s[0]);
	STORE(bar_muted, 0);
	if (tx)
		dock_tx(tx, 1);
	unregister_switcher_tile();
}

static void
publish(CGRect r, int reason, int ori)
{
	struct {
		float x, y, w, h;
		int reason, ori;
	} d = { r.origin.x,    r.origin.y, r.size.width,
	        r.size.height, reason,     ori };

	ORIG(3, int (*)(uint32_t, const void *, uint32_t))(0x4b1, &d,
	                                                   sizeof(d));
	ORIG(2, int (*)(uint32_t, CGRect, int, int))(main_cid, r, reason, ori);
}

static void
restore_imps(unsigned n)
{
	unsigned i;

	for (i = 0; i < n; i++)
		import_page_write(imp_s[i].slot, imp_s[i].saved);
}

int
dock_lifecycle_retire(id bar, const char **err)
{
	unsigned i;
	uint32_t mask, wid;
	CGRect rect;
	int reason, ori;
	void *er = NULL;
	unsigned char shown = 1;

	if (active)
		return 0;
	dock = bar;
	if (prepare(err)) {
		dock = nil;
		return -1;
	}
	main_cid = connection();
	if (newemptyregion(&er) || !er) {
		unregister_switcher_tile();
		dock = nil;
		F("cannot allocate empty Dock region");
	}
	LK(mask_lock);
	empty_region = er;
	UL(mask_lock);
	wid = stripwid();
	if (wid)
		orderedin(main_cid, wid, &shown);
	was_shown = wid ? shown : 0;
	native_orientation = (int)*(int64_t *)IVP(bar_orientation);
	native_rect = CGRectZero;
	native_reason = 0;
	readrect(main_cid, &native_rect, &native_reason, &native_orientation);
	for (i = 0; i < NIMPORTS; i++)
		if (import_page_redirect(imp_s[i].slot, imp_specs[i].rep,
		                         NULL)) {
			restore_imps(i);
			release_empty_region();
			unregister_switcher_tile();
			dock = nil;
			F("cannot write Dock import page");
		}
	if (getmask(main_cid, &mask)) {
		*err = "cannot read Dock edge mask";
		goto rollback;
	}
	MV1(MID(dock, "backgroundEventsController"),
	    "setMaskWithCachedShape:", uint32_t, mask);
	LK(mask_lock);
	if (!captured_mask) {
		*err = "Dock edge region not observed";
		goto rollback_ul;
	}
	if (ORIG(0, int (*)(uint32_t, uint32_t, void *))(
		    main_cid, native_mask & ~STRIP_MOUSE_MASK, empty_region)) {
		*err = "cannot clear Dock edge region";
		goto rollback_ul;
	}
	publish(CGRectZero, 0, native_orientation);
	rect = CGRectNull;
	readrect(main_cid, &rect, &reason, &ori);
	if (!CGRectEqualToRect(rect, CGRectZero)) {
		ORIG(0, int (*)(uint32_t, uint32_t, void *))(
			main_cid, native_mask, native_region);
		publish(native_rect, native_reason, native_orientation);
		*err = "cannot clear Dock geometry";
		goto rollback_ul;
	}
	__atomic_store_n(&tiles, 0, __ATOMIC_RELAXED);
	__atomic_store_n(&regions, 0, __ATOMIC_RELAXED);
	__atomic_store_n(&rectangles, 0, __ATOMIC_RELAXED);
	UL(mask_lock);
	dispose_native();
	return 0;
rollback_ul:
	UL(mask_lock);
rollback:
	restore_imps(NIMPORTS);
	LK(mask_lock);
	clear_mask_state();
	UL(mask_lock);
	release_empty_region();
	unregister_switcher_tile();
	dock = nil;
	return -1;
}

void
dock_lifecycle_restore(void)
{
	CGRect r;
	int reason, ori;
	uint32_t wid;

	if (!active)
		return;
	LK(mask_lock);
	r = native_rect;
	reason = native_reason;
	ori = native_orientation;
	UL(mask_lock);
	restore_native(ori);
	CACHE(r);
	LK(mask_lock);
	restore_imps(NIMPORTS);
	STORE(active, 0);
	wid = stripwid();
	if (was_shown && wid)
		order_window(main_cid, wid, 1, 0);
	MV1(dock, "setFBarWindowShown:", unsigned char,
	    (unsigned char)was_shown);
	MV1(dock, "setFBarWindowNeedsToBeShown:", unsigned char,
	    (unsigned char)was_shown);
	MV(dock, "updateDigTrackingRects");
	ORIG(0, int (*)(uint32_t, uint32_t, void *))(main_cid, native_mask,
	                                             native_region);
	clear_mask_state();
	UL(mask_lock);
	release_empty_region();
	dock = nil;
	publish(r, reason, ori);
}

int
dock_lifecycle_retired(void)
{
	id cur = dock ? MID(dock, "tiles") : nil;

	return LOAD(active) && !bar_ivar(bar_window) && !floorlayer() &&
	       !MID(dock, "windowCopy") && !MID(dock, "tileDragWindow") &&
	       !mak4_count(cur);
}

#define CTR(fn, v)                                              \
        unsigned long fn(void)                                  \
        {                                                       \
                return __atomic_load_n(&(v), __ATOMIC_RELAXED); \
        }
CTR(dock_lifecycle_tiles, tiles)
CTR(dock_lifecycle_regions, regions)
CTR(dock_lifecycle_rectangles, rectangles)
