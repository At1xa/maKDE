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
#include <string.h>

#include "../inject/calls.h"
#include "../objc.h"
#include "import-page.h"
#include "lifecycle.h"

#define STRIP_MOUSE_MASK 0x098003feu

typedef struct {
	unsigned int high, low;
} Psn;
typedef struct {
	id layer;
	const void *witness;
} FloorExistential;
typedef struct {
	unsigned long location, length;
} BarRange;

typedef int (*Mask)(uint32_t, uint32_t, void *);
typedef int (*MaskOnly)(uint32_t, uint32_t);
typedef int (*PublishRect)(uint32_t, CGRect, int, int);
typedef int (*Broadcast)(uint32_t, const void *, uint32_t);
typedef int (*Order)(uint32_t, uint32_t, int, uint32_t);
typedef int (*OrderGroup)(CFTypeRef, uint32_t, int, uint32_t);
typedef id (*FloorInit)(int64_t, __attribute__((swift_context)) id)
	__attribute__((swiftcall));

struct hook {
	const char *class, *selector, *encoding;
	IMP replacement, original;
	Method method;
	Class metaclass;
};

struct bar_hook {
	const char *selector, *encoding;
	IMP replacement, original;
	Method method;
	SEL sel;
};

struct import {
	const char *name;
	void *replacement, *original, *saved, **slot;
};

static id refuseallocation(id, SEL, void *);
static int maskregion(uint32_t, uint32_t, void *);
static int maskonly(uint32_t, uint32_t);
static int publishrect(uint32_t, CGRect, int, int);
static int broadcast(uint32_t, const void *, uint32_t);
static int orderwindow(uint32_t, uint32_t, int, uint32_t);
static int ordergroup(CFTypeRef, uint32_t, int, uint32_t);

static void bar_dirty(id, SEL);
static void bar_void(id, SEL);
static void bar_void_obj(id, SEL, id);
static void bar_void_q(id, SEL, int64_t);
static void bar_void_rect(id, SEL, CGRect);
static void bar_void_dd(id, SEL, double, double);
static void bar_void_obj_q(id, SEL, id, int64_t);
static void bar_void_obj_b(id, SEL, id, unsigned char);
static id bar_id(id, SEL);
static CGRect bar_get_rect(id, SEL);
static void bar_void_obj_obj(id, SEL, id, id);
static void bar_void_obj_q_obj(id, SEL, id, int64_t, id);
static void bar_void_q_obj_obj(id, SEL, int64_t, id, id);
static void bar_void_q_obj(id, SEL, int64_t, id);
static uint64_t bar_q_q(id, SEL, uint64_t);
static void bar_void_ptr(id, SEL, void *);

static struct hook hooks[] = {
	{ "DOCKFileTile", "initWithDock:psn:url:bookmark:",
	  "@48@0:8@16{CPSProcessSerNum=II}24@32@40", (IMP)refuseallocation,
	  NULL, NULL, Nil },
	{ "DOCKProcessTile", "initWithDock:psn:url:bookmark:name:",
	  "@56@0:8@16{CPSProcessSerNum=II}24@32@40@48", (IMP)refuseallocation,
	  NULL, NULL, Nil },
	{ "DOCKFolderTile",
	  "initWithDock:plist:GUID:isStatic:differentLocalization:"
	  "anyStaticsEver:regionCodeChanged:systemHiddenChanged:",
	  "@56@0:8@16@24I32B36B40B44B48B52", (IMP)refuseallocation, NULL, NULL,
	  Nil },
	{ "DOCKURLTile", "initWithDock:url:label:GUID:", "@44@0:8@16@24@32I40",
	  (IMP)refuseallocation, NULL, NULL, Nil },
	{ "DOCKSpacerTile", "initWithDock:", "@24@0:8@16",
	  (IMP)refuseallocation, NULL, NULL, Nil },
	{ "DOCKSmartFolderTile", "initWithDock:plist:", "@32@0:8@16@24",
	  (IMP)refuseallocation, NULL, NULL, Nil },
	{ "DOCKScreenSharingTile", "initWithDock:plist:", "@32@0:8@16@24",
	  (IMP)refuseallocation, NULL, NULL, Nil },
	{ "DockWindowCopy", "initWithDock:", "@24@0:8@16",
	  (IMP)refuseallocation, NULL, NULL, Nil },
	{ "TileDragWindow", "initWithFrame:tile:display:press:",
	  "@80@0:8{CGRect={CGPoint=dd}{CGSize=dd}}16@48@56{DOCKTilePress=dd}"
	  "64",
	  (IMP)refuseallocation, NULL, NULL, Nil },
};

static struct bar_hook bar_hooks[] = {
	{ "makeDirty", "v16@0:8", (IMP)bar_dirty, NULL, NULL, NULL },
	{ "floorFrame", "{CGRect={CGPoint=dd}{CGSize=dd}}16@0:8",
	  (IMP)bar_get_rect, NULL, NULL, NULL },
	{ "setFloorFrame:", "v48@0:8{CGRect={CGPoint=dd}{CGSize=dd}}16",
	  (IMP)bar_void_rect, NULL, NULL, NULL },
	{ "setFloorOrientation:", "v24@0:8q16", (IMP)bar_void_q, NULL, NULL,
	  NULL },
	{ "setFloorGlobalSeparatorPosition:recentPosition:", "v32@0:8d16d24",
	  (IMP)bar_void_dd, NULL, NULL, NULL },
	{ "forceFloorLayout", "v16@0:8", (IMP)bar_void, NULL, NULL, NULL },
	{ "addFloorRecentSeparator", "v16@0:8", (IMP)bar_void, NULL, NULL,
	  NULL },
	{ "removeFloorRecentSeparator", "v16@0:8", (IMP)bar_void, NULL, NULL,
	  NULL },
	{ "activateFloor", "v16@0:8", (IMP)bar_void, NULL, NULL, NULL },
	{ "floorDisplayReconfigured", "v16@0:8", (IMP)bar_void, NULL, NULL,
	  NULL },
	{ "floorScaleFactorChanged", "v16@0:8", (IMP)bar_void, NULL, NULL,
	  NULL },
	{ "maximumHDRHeadroomChanged", "v16@0:8", (IMP)bar_void, NULL, NULL,
	  NULL },
	{ "materialStyleChanged", "v16@0:8", (IMP)bar_void, NULL, NULL, NULL },
	{ "borderStyleChanged", "v16@0:8", (IMP)bar_void, NULL, NULL, NULL },
	{ "insertFloorIntoSuperlayer:atIndex:", "v32@0:8@16q24",
	  (IMP)bar_void_obj_q, NULL, NULL, NULL },
	{ "appearanceDidChange:", "v24@0:8@16", (IMP)bar_void_obj, NULL, NULL,
	  NULL },
	{ "iconAppearanceDidChange:glassOnlyNeedsToChange:", "v28@0:8@16B24",
	  (IMP)bar_void_obj_b, NULL, NULL, NULL },
	{ "trashTile", "@16@0:8", (IMP)bar_id, NULL, NULL, NULL },
	{ "desktopTile", "@16@0:8", (IMP)bar_id, NULL, NULL, NULL },
	{ "separatorTile", "@16@0:8", (IMP)bar_id, NULL, NULL, NULL },
	{ "continuityTile", "@16@0:8", (IMP)bar_id, NULL, NULL, NULL },
	{ "dummyTile", "@16@0:8", (IMP)bar_id, NULL, NULL, NULL },
	{ "addTile:forReason:", "v32@0:8@16@24", (IMP)bar_void_obj_obj, NULL,
	  NULL, NULL },
	{ "insertTile:atIndex:forReason:", "v40@0:8@16q24@32",
	  (IMP)bar_void_obj_q_obj, NULL, NULL, NULL },
	{ "replaceTileAtIndex:withTile:forReason:", "v40@0:8q16@24@32",
	  (IMP)bar_void_q_obj_obj, NULL, NULL, NULL },
	{ "moveTileIdenticalTo:toIndex:forReason:", "v40@0:8@16q24@32",
	  (IMP)bar_void_obj_q_obj, NULL, NULL, NULL },
	{ "removeTileAtIndex:forReason:", "v32@0:8q16@24", (IMP)bar_void_q_obj,
	  NULL, NULL, NULL },
	{ "removeTilesAtIndexes:forReason:", "v32@0:8@16@24",
	  (IMP)bar_void_obj_obj, NULL, NULL, NULL },
	{ "removeTilesIdenticalTo:forReason:", "v32@0:8@16@24",
	  (IMP)bar_void_obj_obj, NULL, NULL, NULL },
	{ "addRecentSeparatorAtIndexIfNecessary:", "Q24@0:8Q16", (IMP)bar_q_q,
	  NULL, NULL, NULL },
	{ "updateDigTrackingRects", "v16@0:8", (IMP)bar_void, NULL, NULL,
	  NULL },
	{ "updateDigTrackingRectsDeferred", "v16@0:8", (IMP)bar_void, NULL,
	  NULL, NULL },
	{ "showAllWindowsWithTransaction:", "v24@0:8^{_SLSTransaction=}16",
	  (IMP)bar_void_ptr, NULL, NULL, NULL },
	{ "showAllWindowsIfNecessaryWithTransaction:",
	  "v24@0:8^{_SLSTransaction=}16", (IMP)bar_void_ptr, NULL, NULL,
	  NULL },
};

static struct import imports[] = {
	{ "CGSSetBackgroundEventMaskAndShape", (void *)maskregion, NULL, NULL,
	  NULL },
	{ "CGSSetBackgroundEventMask", (void *)maskonly, NULL, NULL, NULL },
	{ "SLSSetDockRectWithOrientation", (void *)publishrect, NULL, NULL,
	  NULL },
	{ "CGSPostBroadcastNotification", (void *)broadcast, NULL, NULL,
	  NULL },
	{ "CGSOrderWindow", (void *)orderwindow, NULL, NULL, NULL },
	{ "SLSTransactionOrderWindowGroup", (void *)ordergroup, NULL, NULL,
	  NULL },
};

#define NHOOKS (sizeof(hooks) / sizeof(*hooks))
#define NBAR_HOOKS (sizeof(bar_hooks) / sizeof(*bar_hooks))
#define NIMPORTS (sizeof(imports) / sizeof(*imports))

static id dock, native_region;
static void *empty_region;
static Class floor_cls, window_cls, sep_cls;
static FloorInit floor_init;
static const void *floor_witness;
static Ivar floor_layer, bar_rect, bar_orientation, bar_window;
static uint32_t (*connection)(void), native_mask;
static int (*getmask)(uint32_t, uint32_t *);
static int (*orderedin)(uint32_t, uint32_t, unsigned char *);
static int (*newemptyregion)(void **), (*releaseregion)(void *);
static void (*readrect)(uint32_t, CGRect *, int *, int *);
static void (*asnparts)(CFTypeRef, unsigned int *, unsigned int *);
static void (*trustedforobscuring)(uint32_t, int);
static int (*setwindowproperty)(uint32_t, uint32_t, CFStringRef, CFTypeRef);
static CFArrayRef (*runningapps)(int, CFIndex, const void **, const void **);
static const void **applicationtype, **foregroundtype;
static int captured_mask, active, suppress_dirty, was_shown, native_reason;
static int native_orientation;
static pthread_mutex_t mask_lock = PTHREAD_MUTEX_INITIALIZER;
static unsigned long tiles, regions, rectangles;
static Mask originalmask;
static MaskOnly originalmaskonly;
static PublishRect originalrect;
static Broadcast originalbroadcast;
static Order originalorder;
static OrderGroup originalgroup;
static CGRect native_rect;

static void
cache(CGRect rect)
{
	memcpy((char *)dock + ivar_getOffset(bar_rect), &rect, sizeof(rect));
}

static void
send(id object, const char *sel)
{
	((void (*)(id, SEL))objc_msgSend)(object, sel_registerName(sel));
}

static id
object(id recv, const char *sel)
{
	return ((id (*)(id, SEL))objc_msgSend)(recv, sel_registerName(sel));
}

static uint32_t
windowid(id window)
{
	return ((uint32_t (*)(id, SEL))objc_msgSend)(window,
	                                             sel_registerName("wid"));
}

static uint32_t
stripwid(void)
{
	id w = dock ? object(dock, "window") : nil;

	return w ? windowid(w) : 0;
}

static void
clear_mask_state(void)
{
	send(native_region, "release");
	native_region = nil;
	captured_mask = 0;
}

static void
release_empty_region(void)
{
	void *er;

	pthread_mutex_lock(&mask_lock);
	er = empty_region;
	empty_region = NULL;
	pthread_mutex_unlock(&mask_lock);
	if (er && releaseregion)
		releaseregion(er);
}

static int
floor_is_swift(void)
{
	return ivar_getTypeEncoding(floor_layer)[0] == '\0';
}

static id
floorlayer(void)
{
	FloorExistential e;
	id layer = nil;

	if (!floor_is_swift()) {
		memcpy(&layer, (char *)dock + ivar_getOffset(floor_layer),
		       sizeof(layer));
		return layer;
	}
	memcpy(&e, (char *)dock + ivar_getOffset(floor_layer), sizeof(e));
	return e.layer;
}

static void
set_floor_layer(id layer)
{
	FloorExistential e;

	if (!floor_is_swift()) {
		memcpy((char *)dock + ivar_getOffset(floor_layer), &layer,
		       sizeof(layer));
		return;
	}
	memcpy(&e, (char *)dock + ivar_getOffset(floor_layer), sizeof(e));
	e.layer = layer;
	if (floor_witness)
		e.witness = floor_witness;
	memcpy((char *)dock + ivar_getOffset(floor_layer), &e, sizeof(e));
}

static id
bar_window_get(void)
{
	id w = nil;

	memcpy(&w, (char *)dock + ivar_getOffset(bar_window), sizeof(w));
	return w;
}

static void
bar_window_set(id w)
{
	memcpy((char *)dock + ivar_getOffset(bar_window), &w, sizeof(w));
}

static id
refuseallocation(id self, SEL selector, void *zone)
{
	(void)self;
	(void)selector;
	(void)zone;
	dispatch_group_enter(mak4_calls());
	__atomic_add_fetch(&tiles, 1, __ATOMIC_RELAXED);
	dispatch_group_leave(mak4_calls());
	return nil;
}

static void
installallocation(struct hook *hook)
{
	SEL selector = sel_registerName("allocWithZone:");

	if (!class_addMethod(hook->metaclass, selector, hook->replacement,
	                     method_getTypeEncoding(hook->method)))
		method_setImplementation(hook->method, hook->replacement);
	hook->method = class_getInstanceMethod(hook->metaclass, selector);
}

static IMP
bar_original(SEL selector)
{
	unsigned i;

	for (i = 0; i < NBAR_HOOKS; i++)
		if (bar_hooks[i].sel == selector)
			return bar_hooks[i].original;
	return NULL;
}

static int
bar_skip(id self)
{
	return __atomic_load_n(&active, __ATOMIC_ACQUIRE) && self == dock;
}

static void
bar_dirty(id self, SEL selector)
{
	IMP orig;

	dispatch_group_enter(mak4_calls());
	if (!(__atomic_load_n(&suppress_dirty, __ATOMIC_ACQUIRE) &&
	      self == dock) &&
	    (orig = bar_original(selector)))
		((void (*)(id, SEL))orig)(self, selector);
	dispatch_group_leave(mak4_calls());
}

static void
bar_void(id self, SEL selector)
{
	IMP orig;

	dispatch_group_enter(mak4_calls());
	if (!bar_skip(self) && (orig = bar_original(selector)))
		((void (*)(id, SEL))orig)(self, selector);
	dispatch_group_leave(mak4_calls());
}

static void
bar_void_obj(id self, SEL selector, id a)
{
	IMP orig;

	dispatch_group_enter(mak4_calls());
	if (!bar_skip(self) && (orig = bar_original(selector)))
		((void (*)(id, SEL, id))orig)(self, selector, a);
	dispatch_group_leave(mak4_calls());
}

static void
bar_void_q(id self, SEL selector, int64_t a)
{
	IMP orig;

	dispatch_group_enter(mak4_calls());
	if (!bar_skip(self) && (orig = bar_original(selector)))
		((void (*)(id, SEL, int64_t))orig)(self, selector, a);
	dispatch_group_leave(mak4_calls());
}

static void
bar_void_rect(id self, SEL selector, CGRect r)
{
	IMP orig;

	dispatch_group_enter(mak4_calls());
	if (!bar_skip(self) && (orig = bar_original(selector)))
		((void (*)(id, SEL, CGRect))orig)(self, selector, r);
	dispatch_group_leave(mak4_calls());
}

static void
bar_void_dd(id self, SEL selector, double a, double b)
{
	IMP orig;

	dispatch_group_enter(mak4_calls());
	if (!bar_skip(self) && (orig = bar_original(selector)))
		((void (*)(id, SEL, double, double))orig)(self, selector, a,
		                                          b);
	dispatch_group_leave(mak4_calls());
}

static void
bar_void_obj_q(id self, SEL selector, id a, int64_t b)
{
	IMP orig;

	dispatch_group_enter(mak4_calls());
	if (!bar_skip(self) && (orig = bar_original(selector)))
		((void (*)(id, SEL, id, int64_t))orig)(self, selector, a, b);
	dispatch_group_leave(mak4_calls());
}

static void
bar_void_obj_b(id self, SEL selector, id a, unsigned char b)
{
	IMP orig;

	dispatch_group_enter(mak4_calls());
	if (!bar_skip(self) && (orig = bar_original(selector)))
		((void (*)(id, SEL, id, unsigned char))orig)(self, selector, a,
		                                             b);
	dispatch_group_leave(mak4_calls());
}

static id
bar_id(id self, SEL selector)
{
	IMP orig;
	id r = nil;

	dispatch_group_enter(mak4_calls());
	if (!bar_skip(self) && (orig = bar_original(selector)))
		r = ((id (*)(id, SEL))orig)(self, selector);
	dispatch_group_leave(mak4_calls());
	return r;
}

static CGRect
bar_get_rect(id self, SEL selector)
{
	IMP orig;
	CGRect r = CGRectZero;

	dispatch_group_enter(mak4_calls());
	if (!bar_skip(self) && (orig = bar_original(selector)))
		r = ((CGRect (*)(id, SEL))orig)(self, selector);
	dispatch_group_leave(mak4_calls());
	return r;
}

static void
bar_void_obj_obj(id self, SEL selector, id a, id b)
{
	IMP orig;

	dispatch_group_enter(mak4_calls());
	if (!bar_skip(self) && (orig = bar_original(selector)))
		((void (*)(id, SEL, id, id))orig)(self, selector, a, b);
	dispatch_group_leave(mak4_calls());
}

static void
bar_void_obj_q_obj(id self, SEL selector, id a, int64_t b, id c)
{
	IMP orig;

	dispatch_group_enter(mak4_calls());
	if (!bar_skip(self) && (orig = bar_original(selector)))
		((void (*)(id, SEL, id, int64_t, id))orig)(self, selector, a,
		                                           b, c);
	dispatch_group_leave(mak4_calls());
}

static void
bar_void_q_obj_obj(id self, SEL selector, int64_t a, id b, id c)
{
	IMP orig;

	dispatch_group_enter(mak4_calls());
	if (!bar_skip(self) && (orig = bar_original(selector)))
		((void (*)(id, SEL, int64_t, id, id))orig)(self, selector, a,
		                                           b, c);
	dispatch_group_leave(mak4_calls());
}

static void
bar_void_q_obj(id self, SEL selector, int64_t a, id b)
{
	IMP orig;

	dispatch_group_enter(mak4_calls());
	if (!bar_skip(self) && (orig = bar_original(selector)))
		((void (*)(id, SEL, int64_t, id))orig)(self, selector, a, b);
	dispatch_group_leave(mak4_calls());
}

static uint64_t
bar_q_q(id self, SEL selector, uint64_t a)
{
	IMP orig;
	uint64_t r = a;

	dispatch_group_enter(mak4_calls());
	if (!bar_skip(self) && (orig = bar_original(selector)))
		r = ((uint64_t (*)(id, SEL, uint64_t))orig)(self, selector, a);
	dispatch_group_leave(mak4_calls());
	return r;
}

static void
bar_void_ptr(id self, SEL selector, void *a)
{
	IMP orig;

	dispatch_group_enter(mak4_calls());
	if (!bar_skip(self) && (orig = bar_original(selector)))
		((void (*)(id, SEL, void *))orig)(self, selector, a);
	dispatch_group_leave(mak4_calls());
}

static int
maskregioncall(uint32_t cid, uint32_t mask, void *region)
{
	int suppress;
	void *er;
	int r;

	if (cid == connection()) {
		pthread_mutex_lock(&mask_lock);
		send((id)region, "retain");
		send(native_region, "release");
		native_region = (id)region;
		native_mask = mask;
		captured_mask = 1;
		suppress = __atomic_load_n(&active, __ATOMIC_ACQUIRE);
		if (suppress)
			__atomic_add_fetch(&regions, 1, __ATOMIC_RELAXED);
		er = suppress ? empty_region : NULL;
		if (er)
			CFRetain(er);
		pthread_mutex_unlock(&mask_lock);
		if (suppress) {
			r = originalmask(cid, mask & ~STRIP_MOUSE_MASK, er);
			if (er)
				CFRelease(er);
			return r;
		}
	}
	return originalmask(cid, mask, region);
}

static int
maskregion(uint32_t cid, uint32_t mask, void *region)
{
	int r;

	dispatch_group_enter(mak4_calls());
	r = maskregioncall(cid, mask, region);
	dispatch_group_leave(mak4_calls());
	return r;
}

static int
maskonlycall(uint32_t cid, uint32_t mask)
{
	int suppress;

	if (cid == connection()) {
		pthread_mutex_lock(&mask_lock);
		native_mask = mask;
		suppress = __atomic_load_n(&active, __ATOMIC_ACQUIRE);
		if (suppress)
			__atomic_add_fetch(&regions, 1, __ATOMIC_RELAXED);
		pthread_mutex_unlock(&mask_lock);
		if (suppress)
			return originalmaskonly(cid, mask & ~STRIP_MOUSE_MASK);
	}
	return originalmaskonly(cid, mask);
}

static int
maskonly(uint32_t cid, uint32_t mask)
{
	int r;

	dispatch_group_enter(mak4_calls());
	r = maskonlycall(cid, mask);
	dispatch_group_leave(mak4_calls());
	return r;
}

static int
publishrectcall(uint32_t cid, CGRect rect, int reason, int orientation)
{
	if (__atomic_load_n(&active, __ATOMIC_ACQUIRE) &&
	    cid == connection()) {
		__atomic_add_fetch(&rectangles, 1, __ATOMIC_RELAXED);
		pthread_mutex_lock(&mask_lock);
		native_rect = rect;
		native_reason = reason;
		native_orientation = orientation;
		pthread_mutex_unlock(&mask_lock);
		cache(CGRectZero);
		return 0;
	}
	return originalrect(cid, rect, reason, orientation);
}

static int
publishrect(uint32_t cid, CGRect rect, int reason, int orientation)
{
	int r;

	dispatch_group_enter(mak4_calls());
	r = publishrectcall(cid, rect, reason, orientation);
	dispatch_group_leave(mak4_calls());
	return r;
}

static int
broadcast(uint32_t code, const void *data, uint32_t size)
{
	int r;

	dispatch_group_enter(mak4_calls());
	r = (__atomic_load_n(&active, __ATOMIC_ACQUIRE) && code == 0x4b1) ?
	            0 :
	            originalbroadcast(code, data, size);
	dispatch_group_leave(mak4_calls());
	return r;
}

static int
orderwindow(uint32_t cid, uint32_t wid, int place, uint32_t relative)
{
	uint32_t sw = 0;
	int r;

	dispatch_group_enter(mak4_calls());
	if (__atomic_load_n(&active, __ATOMIC_ACQUIRE) && place &&
	    cid == connection())
		sw = stripwid();
	r = (sw && wid == sw) ? 0 : originalorder(cid, wid, place, relative);
	dispatch_group_leave(mak4_calls());
	return r;
}

static int
ordergroup(CFTypeRef tx, uint32_t wid, int place, uint32_t relative)
{
	uint32_t sw = 0;
	int r;

	dispatch_group_enter(mak4_calls());
	if (__atomic_load_n(&active, __ATOMIC_ACQUIRE) && place)
		sw = stripwid();
	r = (sw && wid == sw) ? 0 : originalgroup(tx, wid, place, relative);
	dispatch_group_leave(mak4_calls());
	return r;
}

static uintptr_t
decode_adrp(const uint32_t *ins)
{
	uint32_t w = *ins;
	int64_t immlo = (w >> 29) & 3;
	int64_t immhi = (int32_t)(w << 8) >> 13;

	return ((uintptr_t)ins & ~(uintptr_t)0xfffu) +
	       (uintptr_t)(((immhi << 2) | immlo) << 12);
}

static const uint32_t *
decode_bl(const uint32_t *ins)
{
	return ins + (((int32_t)(*ins << 6)) >> 6);
}

static FloorInit
match_floor_body(const uint32_t *body, const uint32_t *text_lo,
                 const uint32_t *text_hi, ptrdiff_t floor_off,
                 const void *witness)
{
	const void *stripped =
		ptrauth_strip((void *)witness, ptrauth_key_asda);
	unsigned i;

	for (i = 0; i < 1024 && body + i + 7 <= text_hi; i++) {
		const uint32_t *p = body + i;
		uintptr_t addr;
		ptrdiff_t got_off;
		const uint32_t *target;

		if ((p[0] & 0xfc000000u) != 0x94000000u ||
		    (p[1] & 0x9f00001fu) != 0x90000008u ||
		    (p[2] & 0xffc003ffu) != 0xf9400108u ||
		    (p[3] & 0xfffffc1fu) != 0x8b080009u ||
		    (p[4] & 0x9f00001fu) != 0x90000008u ||
		    (p[5] & 0xffc003ffu) != 0x91000108u || p[6] != 0xa9002120u)
			continue;
		addr = decode_adrp(&p[1]) + (((p[2] >> 10) & 0xfffu) << 3);
		memcpy(&got_off, (const void *)addr, sizeof(got_off));
		if (got_off != floor_off)
			continue;
		addr = decode_adrp(&p[4]) + ((p[5] >> 10) & 0xfffu);
		if ((const void *)addr != stripped)
			continue;
		target = decode_bl(&p[0]);
		if (target < text_lo || target >= text_hi)
			continue;
		return (FloorInit)ptrauth_sign_unauthenticated(
			(void *)target, ptrauth_key_asia, 0);
	}
	return NULL;
}

static FloorInit
decode_floor_init(const uint32_t *thunk, const uint32_t *text_lo,
                  const uint32_t *text_hi, ptrdiff_t floor_off,
                  const void *witness)
{
	unsigned i;

	if (!thunk || thunk < text_lo || thunk >= text_hi)
		return NULL;
	for (i = 0; i < 64 && thunk + i < text_hi; i++) {
		const uint32_t *p = thunk + i;
		uint32_t w = *p;

		if ((w & 0xfc000000u) == 0x94000000u) {
			const uint32_t *body = decode_bl(p);
			FloorInit fn;

			if (body >= text_lo && body + 7 <= text_hi &&
			    (fn = match_floor_body(body, text_lo, text_hi,
			                           floor_off, witness)))
				return fn;
		}
		if (w == 0xd65f03c0u || w == 0xd65f0fffu)
			break;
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
	unsigned long size = 0;
	const uint8_t *text;
	const uint32_t *text_lo, *text_hi, *thunk;
	FloorExistential e;

	if (!m)
		return NULL;
	text = getsectiondata(
		(const struct mach_header_64 *)_dyld_get_image_header(0),
		"__TEXT", "__text", &size);
	if (!text || size < sizeof(uint32_t) * 7)
		return NULL;
	text_lo = (const uint32_t *)text;
	text_hi = (const uint32_t *)(text + (size & ~3UL));
	thunk = ptrauth_strip((void *)method_getImplementation(m),
	                      ptrauth_key_asia);
	memcpy(&e, (char *)dock + ivar_getOffset(floor_layer), sizeof(e));
	if (!e.witness)
		return NULL;
	floor_witness = e.witness;
	return decode_floor_init(thunk, text_lo, text_hi,
	                         ivar_getOffset(floor_layer), floor_witness);
}

Method
dock_method(Class cls, const char *selector, const char *encoding)
{
	Method m = class_getInstanceMethod(cls, sel_registerName(selector));

	return m && !strcmp(method_getTypeEncoding(m), encoding) ? m : NULL;
}

id
dock_bar_retain(void)
{
	Class tx_cls = objc_getClass("DOCKInstallTransaction");
	Class bar_cls = objc_getClass("DockBar");
	Class thread_cls = objc_getClass("DockAnimationThread");
	id snapshot, rows, row, num, tile, bar = nil;
	unsigned long count, i;

	if (!dock_method(tx_cls, "dockContents", "@16@0:8") ||
	    !dock_method(tx_cls, "tileForIdentifer:", "@20@0:8i16") ||
	    !dock_method(bar_cls, "animationThread", "@16@0:8") ||
	    !dock_method(thread_cls, "delegate", "@16@0:8"))
		return nil;
	snapshot = MSG(id, tx_cls, "new");
	rows = object(snapshot, "dockContents");
	count = MSG(unsigned long, rows, "count");
	for (i = 0; i < count; i++) {
		row = MSG1(id, rows, "objectAtIndex:", unsigned long, i);
		if (!(num = MSG1(id, row, "objectForKey:", id, STR("id"))))
			continue;
		tile = MSG1(id, snapshot, "tileForIdentifer:", int,
		            MSG(int, num, "intValue"));
		if (!dock_method(object_getClass(tile), "dock", "@16@0:8"))
			continue;
		bar = object(tile, "dock");
		if (object_getClass(bar) == bar_cls &&
		    object(object(bar, "animationThread"), "delegate") ==
		            bar) {
			send(bar, "retain");
			break;
		}
		bar = nil;
	}
	send(snapshot, "release");
	return bar;
}

static int
prepare_methods(Class cls, const char **error)
{
	Class disp_cls = object_getClass(object(dock, "display"));
	Class space_cls = object_getClass(object(dock, "space"));
	Class bg_cls = objc_getClass("BackgroundEventsController");
	unsigned i;

	for (i = 0; i < NBAR_HOOKS; i++) {
		bar_hooks[i].sel = sel_registerName(bar_hooks[i].selector);
		bar_hooks[i].method = dock_method(cls, bar_hooks[i].selector,
		                                  bar_hooks[i].encoding);
		if (!bar_hooks[i].method)
			return (*error = bar_hooks[i].selector), -1;
		bar_hooks[i].original =
			method_getImplementation(bar_hooks[i].method);
	}
	if (!dock_method(cls, "window", "@16@0:8") ||
	    !dock_method(cls, "windowCopy", "@16@0:8") ||
	    !dock_method(cls, "setWindowCopy:", "v24@0:8@16") ||
	    !dock_method(cls, "tileDragWindow", "@16@0:8") ||
	    !dock_method(cls, "setTileDragWindow:", "v24@0:8@16") ||
	    !dock_method(cls, "display", "@16@0:8") ||
	    !dock_method(cls, "space", "@16@0:8") ||
	    !dock_method(cls, "backgroundEventsController", "@16@0:8") ||
	    !dock_method(cls, "labelLayer", "@16@0:8") ||
	    !dock_method(cls, "writeTimer", "@16@0:8") ||
	    !dock_method(cls, "setWriteTimer:", "v24@0:8@16") ||
	    !dock_method(cls, "fTileGUIDS", "^{__CFSet=}16@0:8") ||
	    !dock_method(cls, "tiles", "@16@0:8") ||
	    !dock_method(cls, "tilesToDelete", "@16@0:8") ||
	    !dock_method(cls, "freeTiles", "@16@0:8") ||
	    !dock_method(cls, "miniWindowTiles", "@16@0:8") ||
	    !dock_method(cls, "setTrashTile:", "v24@0:8@16") ||
	    !dock_method(cls, "setDesktopTile:", "v24@0:8@16") ||
	    !dock_method(cls, "setSeparatorTile:", "v24@0:8@16") ||
	    !dock_method(cls, "setContinuityTile:", "v24@0:8@16") ||
	    !dock_method(cls, "setDummyTile:", "v24@0:8@16") ||
	    !dock_method(cls, "recentSeparatorTile", "@16@0:8") ||
	    !dock_method(cls, "setRecentSeparatorTile:", "v24@0:8@16") ||
	    !dock_method(cls, "setMenuTile:", "v24@0:8@16") ||
	    !dock_method(cls, "setRollTile:", "v24@0:8@16") ||
	    !dock_method(cls, "setCurrentDraggedTile:", "v24@0:8@16") ||
	    !dock_method(cls, "setCurrentSprungTile:", "v24@0:8@16") ||
	    !dock_method(cls, "setCurrentOverTile:", "v24@0:8@16") ||
	    !dock_method(cls, "setPressScaleTile:", "v24@0:8@16") ||
	    !dock_method(cls, "setExternalFishTile:", "v24@0:8@16") ||
	    !dock_method(cls, "setAppsDockletTile:", "v24@0:8@16") ||
	    !dock_method(cls, "setFBarWindowShown:", "v20@0:8B16") ||
	    !dock_method(cls, "setFBarWindowNeedsToBeShown:", "v20@0:8B16") ||
	    !dock_method(cls, "showRecents", "B16@0:8") ||
	    !dock_method(cls, "showRecentCount", "q16@0:8") ||
	    !dock_method(cls,
	                 "createAppTileFromPlist:isStatic:"
	                 "differentLocalization:anyStaticsEver:"
	                 "regionCodeChanged:systemHiddenChanged:",
	                 "@44@0:8@16B24B28B32B36B40") ||
	    !dock_method(cls,
	                 "createOtherTileFromPlist:isStatic:"
	                 "differentLocalization:anyStaticsEver:",
	                 "@36@0:8@16B24B28B32") ||
	    !dock_method(cls,
	                 "addProcessForASN:separatorIndex:updateDirect:"
	                 "atLaunch:isLocked:",
	                 "Q44@0:8@16Q24B32B36B40") ||
	    !dock_method(window_cls, "wid", "I16@0:8") ||
	    !dock_method(window_cls, "layer", "@16@0:8") ||
	    !dock_method(
		    window_cls, "initWithFrame:connection:display:tags:level:",
		    "@68@0:8{CGRect={CGPoint=dd}{CGSize=dd}}16I48I52Q56i64") ||
	    !dock_method(disp_cls, "screenBoundsIncludingMenuBar",
	                 "{CGRect={CGPoint=dd}{CGSize=dd}}16@0:8") ||
	    !dock_method(disp_cls, "identifier", "I16@0:8") ||
	    !dock_method(space_cls,
	                 "addWindow:usingConnection:", "v24@0:8I16I20") ||
	    !dock_method(space_cls, "show", "v16@0:8") ||
	    !dock_method(sep_cls, "initWithDock:", "@24@0:8@16") ||
	    !dock_method(bg_cls, "setMaskWithCachedShape:", "v20@0:8I16"))
		return (*error = "DockBar lifecycle method unavailable"), -1;
	return 0;
}

static int
prepare(const char **error)
{
	Class cls = object_getClass(dock);
	Class calayer = objc_getClass("CALayer");
	id fl;
	unsigned i;

	for (i = 0; i < NHOOKS; i++) {
		Class hc = objc_getClass(hooks[i].class);

		if (!(hooks[i].method = dock_method(hc, hooks[i].selector,
		                                    hooks[i].encoding)))
			return (*error = hooks[i].selector), -1;
		hooks[i].metaclass = object_getClass((id)hc);
		hooks[i].method = class_getClassMethod(
			hc, sel_registerName("allocWithZone:"));
		if (!hooks[i].method ||
		    strcmp(method_getTypeEncoding(hooks[i].method),
		           "@24@0:8^{_NSZone=}16"))
			return (*error =
			                "Dock allocator contract unavailable"),
			       -1;
		hooks[i].original = method_getImplementation(hooks[i].method);
	}
	floor_layer = class_getInstanceVariable(cls, "floorLayer");
	bar_rect = class_getInstanceVariable(cls, "fLastBarRect");
	bar_orientation = class_getInstanceVariable(cls, "barOrientation");
	bar_window = class_getInstanceVariable(cls, "window");
	window_cls = objc_getClass("WALayerKitWindow");
	sep_cls = objc_getClass("DOCKSeparatorTile");
	fl = floorlayer();
	floor_cls = object_getClass(fl);
	if (!floor_layer || !bar_rect || !bar_orientation || !bar_window ||
	    !window_cls || !sep_cls || !fl ||
	    (ivar_getTypeEncoding(floor_layer)[0] != '@' &&
	     ivar_getTypeEncoding(floor_layer)[0] != '\0') ||
	    (calayer && !MSG1(BOOL, fl, "isKindOfClass:", Class, calayer)) ||
	    strncmp(ivar_getTypeEncoding(bar_rect), "{CGRect=", 8) ||
	    strcmp(ivar_getTypeEncoding(bar_orientation), "q") ||
	    ivar_getTypeEncoding(bar_window)[0] != '@' ||
	    !MSG1(BOOL, bar_window_get(), "isKindOfClass:", Class,
	          window_cls) ||
	    !stripwid())
		return (*error = "Dock window lifecycle contract unavailable"),
		       -1;
	floor_init = NULL;
	floor_witness = NULL;
	if (floor_is_swift() && !(floor_init = resolve_floor_init(cls)))
		return (*error = "ModernFloorLayer initializer unavailable"),
		       -1;
	if (prepare_methods(cls, error))
		return -1;
	for (i = 0; i < NIMPORTS; i++) {
		imports[i].original = dlsym(RTLD_DEFAULT, imports[i].name);
		if (!imports[i].original ||
		    !(imports[i].slot =
		              import_page_find_slot(imports[i].original)))
			return (*error = "Dock lifecycle import unavailable"),
			       -1;
		imports[i].saved = *imports[i].slot;
	}
	originalmask = (Mask)imports[0].original;
	originalmaskonly = (MaskOnly)imports[1].original;
	originalrect = (PublishRect)imports[2].original;
	originalbroadcast = (Broadcast)imports[3].original;
	originalorder = (Order)imports[4].original;
	originalgroup = (OrderGroup)imports[5].original;
	connection = dlsym(RTLD_DEFAULT, "CGSMainConnectionID");
	getmask = dlsym(RTLD_DEFAULT, "CGSGetBackgroundEventMask");
	orderedin = dlsym(RTLD_DEFAULT, "CGSWindowIsOrderedIn");
	newemptyregion = dlsym(RTLD_DEFAULT, "CGSNewEmptyRegion");
	releaseregion = dlsym(RTLD_DEFAULT, "CGSReleaseRegion");
	readrect = dlsym(RTLD_DEFAULT, "SLSGetDockRectWithOrientation");
	runningapps =
		dlsym(RTLD_DEFAULT, "_LSCopyMatchingApplicationsWithItems");
	asnparts = dlsym(RTLD_DEFAULT, "_LSASNExtractHighAndLowParts");
	applicationtype = dlsym(RTLD_DEFAULT, "_kLSApplicationTypeKey");
	foregroundtype =
		dlsym(RTLD_DEFAULT, "_kLSApplicationForegroundTypeKey");
	trustedforobscuring =
		dlsym(RTLD_DEFAULT, "SLSWindowSetTrustedForObscuring");
	setwindowproperty = dlsym(RTLD_DEFAULT, "CGSSetWindowProperty");
	if (!connection || !getmask || !readrect || !runningapps ||
	    !asnparts || !applicationtype || !foregroundtype || !orderedin ||
	    !newemptyregion || !releaseregion)
		return (*error = "Dock restoration symbols unavailable"), -1;
	return 0;
}

static int
array_contains_identical(id array, id needle)
{
	unsigned long i, n;

	if (!array || !needle)
		return 0;
	n = MSG(unsigned long, array, "count");
	for (i = 0; i < n; i++)
		if (MSG1(id, array, "objectAtIndex:", unsigned long, i) ==
		    needle)
			return 1;
	return 0;
}

static int
hastile(id contents, CFTypeRef app)
{
	Psn psn, *cand;
	unsigned long count = MSG(unsigned long, contents, "count"), i;

	asnparts(app, &psn.high, &psn.low);
	for (i = 0; i < count; i++) {
		id tile =
			MSG1(id, contents, "objectAtIndex:", unsigned long, i);

		if (class_respondsToSelector(object_getClass(tile),
		                             sel_registerName("psn")) &&
		    (cand = MSG(Psn *, tile, "psn")) &&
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
	unsigned long sep_index, count;
	CFIndex i, n;
	SEL selector;
	unsigned long long (*add)(id, SEL, CFTypeRef, unsigned long long,
	                          unsigned char, unsigned char, unsigned char);

	if (!apps)
		return;
	contents = object(dock, "tiles");
	count = MSG(unsigned long, contents, "count");
	sep = object(dock, "separatorTile");
	sep_index = count;
	for (sep_index = 0; sep_index < count; sep_index++)
		if (MSG1(id, contents, "objectAtIndex:", unsigned long,
		         sep_index) == sep)
			break;
	selector = sel_registerName(
		"addProcessForASN:separatorIndex:updateDirect:atLaunch:"
		"isLocked:");
	add = (void *)objc_msgSend;
	n = CFArrayGetCount(apps);
	for (i = 0; i < n; i++) {
		CFTypeRef app = CFArrayGetValueAtIndex(apps, i);

		if (!hastile(contents, app))
			sep_index = (unsigned long)add(dock, selector, app,
			                               sep_index, 0, 1, 0);
	}
	CFRelease(apps);
}

static Class
tx_begin(void)
{
	Class tx = objc_getClass("CATransaction");

	if (!tx)
		return Nil;
	send((id)tx, "begin");
	MSG1(void, (id)tx, "setDisableActions:", unsigned char, 1);
	return tx;
}

static void
tx_end(Class tx)
{
	if (!tx)
		return;
	send((id)tx, "commit");
	send((id)tx, "flush");
}

static void
dispose_tiles(void)
{
	id cur_tiles = object(dock, "tiles");
	id mini = object(dock, "miniWindowTiles");
	id snap, label;
	unsigned long count, i;
	Class idx_cls = objc_getClass("NSIndexSet");
	CFTypeRef guids;

	snap = cur_tiles ? MSG(id, cur_tiles, "copy") : nil;
	count = snap ? MSG(unsigned long, snap, "count") : 0;
	for (i = 0; i < count; i++) {
		id tile = MSG1(id, snap, "objectAtIndex:", unsigned long, i);
		Class tc = object_getClass(tile);

		if (!array_contains_identical(mini, tile) &&
		    class_respondsToSelector(
			    tc, sel_registerName("willBeRemovedFromDock")))
			send(tile, "willBeRemovedFromDock");
		if (class_respondsToSelector(tc,
		                             sel_registerName("removeLayer")))
			send(tile, "removeLayer");
	}
	if (count) {
		if (idx_cls &&
		    class_respondsToSelector(
			    object_getClass((id)idx_cls),
			    sel_registerName("indexSetWithIndexesInRange:"))) {
			BarRange r = { 0, count };
			id idx = ((id (*)(id, SEL, BarRange))objc_msgSend)(
				(id)idx_cls,
				sel_registerName(
					"indexSetWithIndexesInRange:"),
				r);

			MSG2(void, dock, "removeTilesAtIndexes:forReason:", id,
			     idx, id, STR("mak4-retire"));
		} else {
			for (i = count; i > 0; i--)
				MSG2(void, dock,
				     "removeTileAtIndex:forReason:", int64_t,
				     (int64_t)(i - 1), id, STR("mak4-retire"));
		}
	}
	send(snap, "release");
	send(object(dock, "tilesToDelete"), "removeAllObjects");
	send(object(dock, "freeTiles"), "removeAllObjects");
	guids = MSG(CFTypeRef, dock, "fTileGUIDS");
	if (guids && CFGetTypeID(guids) == CFSetGetTypeID())
		CFSetRemoveAllValues((CFMutableSetRef)guids);
	label = object(dock, "labelLayer");
	if (label && class_respondsToSelector(object_getClass(label),
	                                      sel_registerName("detach")))
		send(label, "detach");
	MSG1(void, dock, "setTrashTile:", id, nil);
	MSG1(void, dock, "setDesktopTile:", id, nil);
	MSG1(void, dock, "setSeparatorTile:", id, nil);
	MSG1(void, dock, "setContinuityTile:", id, nil);
	MSG1(void, dock, "setDummyTile:", id, nil);
	MSG1(void, dock, "setRecentSeparatorTile:", id, nil);
	MSG1(void, dock, "setMenuTile:", id, nil);
	MSG1(void, dock, "setRollTile:", id, nil);
	MSG1(void, dock, "setCurrentDraggedTile:", id, nil);
	MSG1(void, dock, "setCurrentSprungTile:", id, nil);
	MSG1(void, dock, "setCurrentOverTile:", id, nil);
	MSG1(void, dock, "setPressScaleTile:", id, nil);
	MSG1(void, dock, "setExternalFishTile:", id, nil);
	MSG1(void, dock, "setAppsDockletTile:", id, nil);
}

static void
dispose_native(void)
{
	id timer, old_floor, old_win;
	Class tx;
	unsigned i;

	timer = object(dock, "writeTimer");
	if (timer) {
		dispatch_source_cancel((dispatch_source_t)timer);
		MSG1(void, dock, "setWriteTimer:", id, nil);
	}
	__atomic_store_n(&suppress_dirty, 1, __ATOMIC_RELEASE);
	method_setImplementation(bar_hooks[0].method,
	                         bar_hooks[0].replacement);
	dispose_tiles();
	for (i = 1; i < NBAR_HOOKS; i++)
		method_setImplementation(bar_hooks[i].method,
		                         bar_hooks[i].replacement);
	for (i = 0; i < NHOOKS; i++)
		installallocation(&hooks[i]);
	__atomic_store_n(&active, 1, __ATOMIC_RELEASE);
	tx = tx_begin();
	old_floor = floorlayer();
	if (old_floor) {
		send(old_floor, "removeFromSuperlayer");
		set_floor_layer(nil);
		send(old_floor, "release");
	}
	MSG1(void, dock, "setWindowCopy:", id, nil);
	MSG1(void, dock, "setTileDragWindow:", id, nil);
	old_win = bar_window_get();
	if (old_win) {
		originalorder(connection(), windowid(old_win), 0, 0);
		bar_window_set(nil);
		send(old_win, "release");
	}
	MSG1(void, dock, "setFBarWindowShown:", unsigned char, 0);
	MSG1(void, dock, "setFBarWindowNeedsToBeShown:", unsigned char, 0);
	cache(CGRectZero);
	tx_end(tx);
}

static void
add_valid_tile(id tile, id reason)
{
	if (!tile)
		return;
	if (class_respondsToSelector(object_getClass(tile),
	                             sel_registerName("valid")) &&
	    !MSG(unsigned char, tile, "valid"))
		return;
	MSG2(void, dock, "addTile:forReason:", id, tile, id, reason);
}

static void
restore_pref_apps(CFStringRef app_id, CFStringRef key, int recents, id reason)
{
	CFPropertyListRef list = CFPreferencesCopyAppValue(key, app_id);
	CFIndex count, limit, i;
	int sep_added = 0;
	id (*create_app)(id, SEL, id, unsigned char, unsigned char,
	                 unsigned char, unsigned char, unsigned char);
	SEL sel;

	if (!list || CFGetTypeID(list) != CFArrayGetTypeID()) {
		if (list)
			CFRelease(list);
		return;
	}
	count = CFArrayGetCount((CFArrayRef)list);
	limit = count;
	if (recents) {
		int64_t max = MSG(int64_t, dock, "showRecentCount");

		if (max > 0 && max < limit)
			limit = (CFIndex)max;
	}
	sel = sel_registerName("createAppTileFromPlist:isStatic:"
	                       "differentLocalization:anyStaticsEver:"
	                       "regionCodeChanged:systemHiddenChanged:");
	create_app = (void *)objc_msgSend;
	for (i = 0; i < limit; i++) {
		CFTypeRef item = CFArrayGetValueAtIndex((CFArrayRef)list, i);
		id tile;

		if (!item || CFGetTypeID(item) != CFDictionaryGetTypeID())
			continue;
		tile = create_app(dock, sel, (id)item, 0, 0, 0, 0, 0);
		if (!tile)
			continue;
		if (class_respondsToSelector(object_getClass(tile),
		                             sel_registerName("valid")) &&
		    !MSG(unsigned char, tile, "valid"))
			continue;
		if (recents) {
			if (!sep_added) {
				if (!object(dock, "recentSeparatorTile")) {
					id sep = ((id (*)(id, SEL,
					                  id))objc_msgSend)(
						MSG1(id, (id)sep_cls,
						     "allocWithZone:", void *,
						     NULL),
						sel_registerName(
							"initWithDock:"),
						dock);

					if (sep) {
						MSG1(void, dock,
						     "setRecentSeparatorTile:",
						     id, sep);
						send(sep, "release");
					}
				}
				add_valid_tile(
					object(dock, "recentSeparatorTile"),
					reason);
				send(dock, "addFloorRecentSeparator");
				sep_added = 1;
			}
			if (class_respondsToSelector(
				    object_getClass(tile),
				    sel_registerName("setIsRecent:")))
				MSG1(void, tile, "setIsRecent:", unsigned char,
				     1);
		}
		MSG2(void, dock, "addTile:forReason:", id, tile, id, reason);
	}
	CFRelease(list);
}

static void
restore_pref_others(CFStringRef app_id, id reason)
{
	CFPropertyListRef list =
		CFPreferencesCopyAppValue(CFSTR("persistent-others"), app_id);
	CFIndex count, i;
	id (*create_other)(id, SEL, id, unsigned char, unsigned char,
	                   unsigned char);
	SEL sel;

	if (!list || CFGetTypeID(list) != CFArrayGetTypeID()) {
		if (list)
			CFRelease(list);
		return;
	}
	count = CFArrayGetCount((CFArrayRef)list);
	sel = sel_registerName("createOtherTileFromPlist:isStatic:"
	                       "differentLocalization:anyStaticsEver:");
	create_other = (void *)objc_msgSend;
	for (i = 0; i < count; i++) {
		CFTypeRef item = CFArrayGetValueAtIndex((CFArrayRef)list, i);
		id tile;

		if (!item || CFGetTypeID(item) != CFDictionaryGetTypeID())
			continue;
		tile = create_other(dock, sel, (id)item, 0, 0, 0);
		add_valid_tile(tile, reason);
	}
	CFRelease(list);
}

static void
restore_tiles(void)
{
	CFStringRef app_id = CFSTR("com.apple.dock");
	id reason = STR("mak4-restore");
	id mini, cur_tiles;
	unsigned long count, i;

	add_valid_tile(object(dock, "desktopTile"), reason);
	restore_pref_apps(app_id, CFSTR("persistent-apps"), 0, reason);
	if (MSG(unsigned char, dock, "showRecents"))
		restore_pref_apps(app_id, CFSTR("recent-apps"), 1, reason);
	add_valid_tile(object(dock, "separatorTile"), reason);
	restore_pref_others(app_id, reason);
	mini = object(dock, "miniWindowTiles");
	cur_tiles = object(dock, "tiles");
	count = mini ? MSG(unsigned long, mini, "count") : 0;
	for (i = 0; i < count; i++) {
		id tile = MSG1(id, mini, "objectAtIndex:", unsigned long, i);

		if (!array_contains_identical(cur_tiles, tile))
			MSG2(void, dock, "addTile:forReason:", id, tile, id,
			     reason);
	}
	add_valid_tile(object(dock, "trashTile"), reason);
	restoreapps();
}

static id
recreate_window(uint32_t cid)
{
	id disp = object(dock, "display");
	CGRect frame = MSG(CGRect, disp, "screenBoundsIncludingMenuBar");
	uint32_t did = MSG(uint32_t, disp, "identifier");
	id alloced = MSG1(id, (id)window_cls, "allocWithZone:", void *, NULL);
	id w = ((id (*)(id, SEL, CGRect, uint32_t, uint32_t, uint64_t,
	                int))objc_msgSend)(
		alloced,
		sel_registerName(
			"initWithFrame:connection:display:tags:level:"),
		frame, cid, did, 0x20000000000ULL, 0x14);
	id layer, space;
	uint32_t wid;

	if (!w)
		return nil;
	bar_window_set(w);
	layer = object(w, "layer");
	if (layer && class_respondsToSelector(
			     object_getClass(layer),
			     sel_registerName("setAllowsGroupBlending:")))
		MSG1(void, layer, "setAllowsGroupBlending:", unsigned char, 0);
	wid = windowid(w);
	if (wid && trustedforobscuring)
		trustedforobscuring(wid, 1);
	if (wid && setwindowproperty)
		setwindowproperty(cid, wid, CFSTR("kCGSWindowTitle"),
		                  CFSTR("Dock"));
	space = object(dock, "space");
	if (space && wid) {
		MSG2(void, space, "addWindow:usingConnection:", uint32_t, wid,
		     uint32_t, cid);
		send(space, "show");
	}
	return w;
}

static void
recreate_floor(id w, int orientation)
{
	id f;

	if (floor_is_swift()) {
		id alloced = MSG1(id, (id)floor_cls, "allocWithZone:", void *,
		                  NULL);

		f = floor_init ? floor_init((int64_t)orientation, alloced) :
		                 nil;
	} else {
		f = MSG(id, (id)floor_cls, "new");
	}
	if (!f)
		return;
	set_floor_layer(f);
	MSG2(void, dock, "insertFloorIntoSuperlayer:atIndex:", id,
	     object(w, "layer"), int64_t, 0);
	send(dock, "activateFloor");
	MSG1(void, dock, "setFloorOrientation:", int64_t,
	     (int64_t)orientation);
}

static void
restore_native(int orientation)
{
	unsigned i;
	Class tx;
	id w;

	for (i = 0; i < NHOOKS; i++)
		method_setImplementation(hooks[i].method, hooks[i].original);
	for (i = 1; i < NBAR_HOOKS; i++)
		method_setImplementation(bar_hooks[i].method,
		                         bar_hooks[i].original);
	tx = tx_begin();
	w = recreate_window(connection());
	if (w)
		recreate_floor(w, orientation);
	restore_tiles();
	method_setImplementation(bar_hooks[0].method, bar_hooks[0].original);
	__atomic_store_n(&suppress_dirty, 0, __ATOMIC_RELEASE);
	tx_end(tx);
}

static int
windowshown(void)
{
	unsigned char s = 1;
	uint32_t wid = stripwid();

	if (!wid)
		return 0;
	orderedin(connection(), wid, &s);
	return s;
}

static void
publish(CGRect rect, int reason, int orientation)
{
	struct {
		float x, y, width, height;
		int reason, orientation;
	} data = { rect.origin.x,    rect.origin.y, rect.size.width,
	           rect.size.height, reason,        orientation };

	originalbroadcast(0x4b1, &data, sizeof(data));
	originalrect(connection(), rect, reason, orientation);
}

int
dock_lifecycle_retire(id bar, const char **error)
{
	unsigned i;
	uint32_t mask;
	CGRect rect;
	int reason, orientation;
	void *er = NULL;

	if (active)
		return 0;
	dock = bar;
	if (prepare(error)) {
		dock = nil;
		return -1;
	}
	if (newemptyregion(&er) || !er) {
		dock = nil;
		return (*error = "cannot allocate empty Dock region"), -1;
	}
	pthread_mutex_lock(&mask_lock);
	empty_region = er;
	pthread_mutex_unlock(&mask_lock);
	was_shown = windowshown();
	native_orientation = (int)*(
		int64_t *)((char *)dock + ivar_getOffset(bar_orientation));
	native_rect = CGRectZero;
	native_reason = 0;
	readrect(connection(), &native_rect, &native_reason,
	         &native_orientation);
	for (i = 0; i < NIMPORTS; i++)
		if (import_page_redirect(imports[i].slot,
		                         imports[i].replacement,
		                         NULL) != KERN_SUCCESS) {
			while (i--)
				import_page_write(imports[i].slot,
				                  imports[i].saved);
			release_empty_region();
			dock = nil;
			return (*error = "cannot write Dock lifecycle import "
			                 "page"),
			       -1;
		}
	if (getmask(connection(), &mask)) {
		*error = "cannot read Dock edge mask";
		goto rollback;
	}
	MSG1(void, object(dock, "backgroundEventsController"),
	     "setMaskWithCachedShape:", uint32_t, mask);
	pthread_mutex_lock(&mask_lock);
	if (!captured_mask) {
		pthread_mutex_unlock(&mask_lock);
		*error = "Dock edge region was not observed";
		goto rollback;
	}
	if (originalmask(connection(), native_mask & ~STRIP_MOUSE_MASK,
	                 empty_region)) {
		pthread_mutex_unlock(&mask_lock);
		*error = "cannot clear Dock edge region";
		goto rollback;
	}
	publish(CGRectZero, 0, native_orientation);
	rect = CGRectNull;
	readrect(connection(), &rect, &reason, &orientation);
	if (!CGRectEqualToRect(rect, CGRectZero)) {
		originalmask(connection(), native_mask, native_region);
		pthread_mutex_unlock(&mask_lock);
		publish(native_rect, native_reason, native_orientation);
		*error = "cannot clear Dock geometry";
		goto rollback;
	}
	__atomic_store_n(&tiles, 0, __ATOMIC_RELAXED);
	__atomic_store_n(&regions, 0, __ATOMIC_RELAXED);
	__atomic_store_n(&rectangles, 0, __ATOMIC_RELAXED);
	pthread_mutex_unlock(&mask_lock);
	dispose_native();
	return 0;
rollback:
	for (i = 0; i < NIMPORTS; i++)
		import_page_write(imports[i].slot, imports[i].saved);
	pthread_mutex_lock(&mask_lock);
	clear_mask_state();
	pthread_mutex_unlock(&mask_lock);
	release_empty_region();
	dock = nil;
	return -1;
}

void
dock_lifecycle_restore(void)
{
	CGRect rect;
	int reason, orientation;
	uint32_t wid;
	unsigned i;

	if (!active)
		return;
	pthread_mutex_lock(&mask_lock);
	rect = native_rect;
	reason = native_reason;
	orientation = native_orientation;
	pthread_mutex_unlock(&mask_lock);
	restore_native(orientation);
	cache(rect);
	pthread_mutex_lock(&mask_lock);
	for (i = 0; i < NIMPORTS; i++)
		import_page_write(imports[i].slot, imports[i].saved);
	__atomic_store_n(&active, 0, __ATOMIC_RELEASE);
	wid = stripwid();
	if (was_shown && wid)
		originalorder(connection(), wid, 1, 0);
	MSG1(void, dock, "setFBarWindowShown:", unsigned char,
	     (unsigned char)was_shown);
	MSG1(void, dock, "setFBarWindowNeedsToBeShown:", unsigned char,
	     (unsigned char)was_shown);
	send(dock, "updateDigTrackingRects");
	originalmask(connection(), native_mask, native_region);
	clear_mask_state();
	pthread_mutex_unlock(&mask_lock);
	release_empty_region();
	dock = nil;
	publish(rect, reason, orientation);
}

int
dock_lifecycle_retired(void)
{
	id cur_tiles = dock ? object(dock, "tiles") : nil;

	return __atomic_load_n(&active, __ATOMIC_ACQUIRE) &&
	       !bar_window_get() && !floorlayer() &&
	       !object(dock, "windowCopy") &&
	       !object(dock, "tileDragWindow") &&
	       (!cur_tiles || !MSG(unsigned long, cur_tiles, "count"));
}

unsigned long
dock_lifecycle_tiles(void)
{
	return __atomic_load_n(&tiles, __ATOMIC_RELAXED);
}

unsigned long
dock_lifecycle_regions(void)
{
	return __atomic_load_n(&regions, __ATOMIC_RELAXED);
}

unsigned long
dock_lifecycle_rectangles(void)
{
	return __atomic_load_n(&rectangles, __ATOMIC_RELAXED);
}
