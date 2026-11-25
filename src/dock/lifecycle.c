#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <pthread.h>
#include <ptrauth.h>
#include <stdint.h>
#include <string.h>

#include "../inject/calls.h"
#include "../objc.h"
#include "import-page.h"
#include "lifecycle.h"

typedef struct { unsigned int high, low; } Psn;
typedef int (*Mask)(uint32_t, uint32_t, void *);
typedef int (*PublishRect)(uint32_t, CGRect, int, int);
typedef int (*Broadcast)(uint32_t, const void *, uint32_t);
typedef int (*Order)(uint32_t, uint32_t, int, uint32_t);
typedef int (*OrderGroup)(CFTypeRef, uint32_t, int, uint32_t);

struct hook { const char *class, *selector, *encoding; IMP replacement, original; Method method; Class metaclass; };
struct import { const char *name; void *replacement, *original, *saved, **slot; };

static id refuseallocation(id, SEL, void *);
static int maskregion(uint32_t cid, uint32_t mask, void *region);
static int publishrect(uint32_t cid, CGRect rect, int reason, int orientation);
static int broadcast(uint32_t code, const void *data, uint32_t size);
static int orderwindow(uint32_t cid, uint32_t wid, int place, uint32_t relative);
static int ordergroup(CFTypeRef transaction, uint32_t wid, int place, uint32_t relative);

static struct hook hooks[] = {
	{ "DOCKFileTile", "initWithDock:psn:url:bookmark:", "@48@0:8@16{CPSProcessSerNum=II}24@32@40", (IMP)refuseallocation, NULL, NULL, Nil },
	{ "DockWindowCopy", "initWithDock:", "@24@0:8@16", (IMP)refuseallocation, NULL, NULL, Nil },
};
static struct import imports[] = {
	{ "CGSSetBackgroundEventMaskAndShape", (void *)maskregion, NULL, NULL, NULL },
	{ "SLSSetDockRectWithOrientation", (void *)publishrect, NULL, NULL, NULL },
	{ "CGSPostBroadcastNotification", (void *)broadcast, NULL, NULL, NULL },
	{ "CGSOrderWindow", (void *)orderwindow, NULL, NULL, NULL },
	{ "SLSTransactionOrderWindowGroup", (void *)ordergroup, NULL, NULL, NULL },
};
#define NHOOKS (sizeof(hooks) / sizeof(*hooks))
#define NIMPORTS (sizeof(imports) / sizeof(*imports))

static id dock, native_region;
static Ivar floor_layer, bar_rect, bar_orientation;
static uint32_t (*connection)(void), native_mask;
static int (*getmask)(uint32_t, uint32_t *), (*orderedin)(uint32_t, uint32_t, unsigned char *);
static void (*readrect)(uint32_t, CGRect *, int *, int *), (*asnparts)(CFTypeRef, unsigned int *, unsigned int *);
static CFArrayRef (*runningapps)(int, CFIndex, const void **, const void **);
static const void **applicationtype, **foregroundtype;
static int captured_mask, active, was_shown, native_reason, native_orientation;
static pthread_mutex_t mask_lock = PTHREAD_MUTEX_INITIALIZER;
static unsigned long tiles, regions, rectangles;
static Mask originalmask;
static PublishRect originalrect;
static Broadcast originalbroadcast;
static Order originalorder;
static OrderGroup originalgroup;
static CGRect native_rect;

static void cache(CGRect rect) { memcpy((char *)dock + ivar_getOffset(bar_rect), &rect, sizeof(rect)); }
static void send(id object, const char *sel) { ((void (*)(id, SEL))objc_msgSend)(object, sel_registerName(sel)); }
static id object(id recv, const char *sel) { return ((id (*)(id, SEL))objc_msgSend)(recv, sel_registerName(sel)); }
static uint32_t windowid(id window) { return ((uint32_t (*)(id, SEL))objc_msgSend)(window, sel_registerName("wid")); }

static id
floorlayer(void)
{
	id layer;
	if (ivar_getTypeEncoding(floor_layer)[0] == '@') return object_getIvar(dock, floor_layer);
	memcpy(&layer, (char *)dock + ivar_getOffset(floor_layer), sizeof(layer));
	return layer;
}

static id
refuseallocation(id self, SEL selector, void *zone)
{
	(void)self; (void)selector; (void)zone;
	dispatch_group_enter(mak4_calls());
	__atomic_add_fetch(&tiles, 1, __ATOMIC_RELAXED);
	dispatch_group_leave(mak4_calls());
	return nil;
}

static void
installallocation(struct hook *hook)
{
	SEL selector = sel_registerName("allocWithZone:");
	if (!class_addMethod(hook->metaclass, selector, hook->replacement, method_getTypeEncoding(hook->method)))
		method_setImplementation(hook->method, hook->replacement);
	hook->method = class_getInstanceMethod(hook->metaclass, selector);
}

#define LIFE_WRAP(fn, ret, params, call) \
	static ret fn params { ret r; dispatch_group_enter(mak4_calls()); r = call; dispatch_group_leave(mak4_calls()); return r; }

static int
maskregioncall(uint32_t cid, uint32_t mask, void *region)
{
	if (cid == connection()) {
		int suppress;
		pthread_mutex_lock(&mask_lock);
		send((id)region, "retain"); send(native_region, "release");
		native_region = (id)region; native_mask = mask; captured_mask = 1;
		suppress = __atomic_load_n(&active, __ATOMIC_ACQUIRE);
		if (suppress) __atomic_add_fetch(&regions, 1, __ATOMIC_RELAXED);
		pthread_mutex_unlock(&mask_lock);
		if (suppress) return originalmask(cid, mask, region);
	}
	return originalmask(cid, mask, region);
}
LIFE_WRAP(maskregion, int, (uint32_t cid, uint32_t mask, void *region), maskregioncall(cid, mask, region))

static int
publishrectcall(uint32_t cid, CGRect rect, int reason, int orientation)
{
	if (__atomic_load_n(&active, __ATOMIC_ACQUIRE) && cid == connection()) {
		__atomic_add_fetch(&rectangles, 1, __ATOMIC_RELAXED);
		pthread_mutex_lock(&mask_lock);
		native_rect = rect; native_reason = reason; native_orientation = orientation;
		pthread_mutex_unlock(&mask_lock);
		return cache(CGRectZero), 0;
	}
	return originalrect(cid, rect, reason, orientation);
}
LIFE_WRAP(publishrect, int, (uint32_t cid, CGRect rect, int reason, int orientation), publishrectcall(cid, rect, reason, orientation))

LIFE_WRAP(broadcast, int, (uint32_t code, const void *data, uint32_t size),
    (__atomic_load_n(&active, __ATOMIC_ACQUIRE) && code == 0x4b1) ? 0 : originalbroadcast(code, data, size))

LIFE_WRAP(orderwindow, int, (uint32_t cid, uint32_t wid, int place, uint32_t relative),
    (__atomic_load_n(&active, __ATOMIC_ACQUIRE) && place && cid == connection() && wid == windowid(object(dock, "window"))) ? 0 : originalorder(cid, wid, place, relative))

LIFE_WRAP(ordergroup, int, (CFTypeRef tx, uint32_t wid, int place, uint32_t relative),
    (__atomic_load_n(&active, __ATOMIC_ACQUIRE) && place && wid == windowid(object(dock, "window"))) ? 0 : originalgroup(tx, wid, place, relative))

Method
dock_method(Class cls, const char *selector, const char *encoding)
{
	Method m = class_getInstanceMethod(cls, sel_registerName(selector));
	return m && !strcmp(method_getTypeEncoding(m), encoding) ? m : NULL;
}

id
dock_bar_retain(void)
{
	Class tx_cls = objc_getClass("DOCKInstallTransaction"), bar_cls = objc_getClass("DockBar"), thread_cls = objc_getClass("DockAnimationThread");
	id snapshot, rows, row, num, tile, bar = nil;
	unsigned long count;

	if (!dock_method(tx_cls, "dockContents", "@16@0:8") || !dock_method(tx_cls, "tileForIdentifer:", "@20@0:8i16") ||
	    !dock_method(bar_cls, "animationThread", "@16@0:8") || !dock_method(thread_cls, "delegate", "@16@0:8"))
		return nil;
	snapshot = MSG(id, tx_cls, "new");
	rows = object(snapshot, "dockContents");
	count = MSG(unsigned long, rows, "count");
	for (unsigned long i = 0; i < count; i++) {
		row = MSG1(id, rows, "objectAtIndex:", unsigned long, i);
		if (!(num = MSG1(id, row, "objectForKey:", id, STR("id")))) continue;
		tile = MSG1(id, snapshot, "tileForIdentifer:", int, MSG(int, num, "intValue"));
		if (!dock_method(object_getClass(tile), "dock", "@16@0:8")) continue;
		bar = object(tile, "dock");
		if (object_getClass(bar) == bar_cls && object(object(bar, "animationThread"), "delegate") == bar) {
			send(bar, "retain");
			break;
		}
		bar = nil;
	}
	send(snapshot, "release");
	return bar;
}

static int
prepare(const char **error)
{
	Class cls = object_getClass(dock), window = objc_getClass("WAWindow");
	for (unsigned i = 0; i < NHOOKS; i++) {
		Class hc = objc_getClass(hooks[i].class);
		if (!(hooks[i].method = dock_method(hc, hooks[i].selector, hooks[i].encoding)))
			return (*error = hooks[i].selector), -1;
		hooks[i].metaclass = object_getClass((id)hc);
		hooks[i].method = class_getClassMethod(hc, sel_registerName("allocWithZone:"));
		if (!hooks[i].method || strcmp(method_getTypeEncoding(hooks[i].method), "@24@0:8^{_NSZone=}16"))
			return (*error = "Dock class allocator contract unavailable"), -1;
		hooks[i].original = method_getImplementation(hooks[i].method);
	}
	floor_layer = class_getInstanceVariable(cls, "floorLayer");
	bar_rect = class_getInstanceVariable(cls, "fLastBarRect");
	bar_orientation = class_getInstanceVariable(cls, "barOrientation");
	if (!floor_layer || !bar_rect || !bar_orientation ||
	    (ivar_getTypeEncoding(floor_layer)[0] != '@' && ivar_getTypeEncoding(floor_layer)[0] != '\0') ||
	    !MSG1(BOOL, floorlayer(), "isKindOfClass:", Class, objc_getClass("CALayer")) ||
	    strncmp(ivar_getTypeEncoding(bar_rect), "{CGRect=", 8) || strcmp(ivar_getTypeEncoding(bar_orientation), "q") ||
	    !dock_method(cls, "window", "@16@0:8") || !dock_method(cls, "windowCopy", "@16@0:8") ||
	    !dock_method(cls, "setWindowCopy:", "v24@0:8@16") || !dock_method(cls, "tiles", "@16@0:8") ||
	    !dock_method(cls, "separatorTile", "@16@0:8") || !dock_method(cls, "backgroundEventsController", "@16@0:8") ||
	    !dock_method(cls, "addProcessForASN:separatorIndex:updateDirect:atLaunch:isLocked:", "Q44@0:8@16Q24B32B36B40") ||
	    !dock_method(window, "wid", "I16@0:8") ||
	    !dock_method(objc_getClass("BackgroundEventsController"), "setMaskWithCachedShape:", "v20@0:8I16") ||
	    !windowid(object(dock, "window")))
		return (*error = "Dock window lifecycle contract unavailable"), -1;
	for (unsigned i = 0; i < NIMPORTS; i++) {
		imports[i].original = dlsym(RTLD_DEFAULT, imports[i].name);
		if (!imports[i].original || !(imports[i].slot = import_page_find_slot(imports[i].original)))
			return (*error = "Dock lifecycle import unavailable"), -1;
		imports[i].saved = *imports[i].slot;
	}
	originalmask = (Mask)imports[0].original; originalrect = (PublishRect)imports[1].original;
	originalbroadcast = (Broadcast)imports[2].original; originalorder = (Order)imports[3].original;
	originalgroup = (OrderGroup)imports[4].original;
	connection = dlsym(RTLD_DEFAULT, "CGSMainConnectionID");
	getmask = dlsym(RTLD_DEFAULT, "CGSGetBackgroundEventMask");
	orderedin = dlsym(RTLD_DEFAULT, "CGSWindowIsOrderedIn");
	readrect = dlsym(RTLD_DEFAULT, "SLSGetDockRectWithOrientation");
	runningapps = dlsym(RTLD_DEFAULT, "_LSCopyMatchingApplicationsWithItems");
	asnparts = dlsym(RTLD_DEFAULT, "_LSASNExtractHighAndLowParts");
	applicationtype = dlsym(RTLD_DEFAULT, "_kLSApplicationTypeKey");
	foregroundtype = dlsym(RTLD_DEFAULT, "_kLSApplicationForegroundTypeKey");
	if (!connection || !getmask || !readrect || !runningapps || !asnparts || !applicationtype || !foregroundtype || !orderedin)
		return (*error = "Dock restoration symbols unavailable"), -1;
	return 0;
}

static int
hastile(id contents, CFTypeRef app)
{
	Psn psn, *cand;
	unsigned long count = ((unsigned long (*)(id, SEL))objc_msgSend)(contents, sel_registerName("count"));
	asnparts(app, &psn.high, &psn.low);
	for (unsigned long i = 0; i < count; i++) {
		id tile = ((id (*)(id, SEL, unsigned long))objc_msgSend)(contents, sel_registerName("objectAtIndex:"), i);
		if (class_respondsToSelector(object_getClass(tile), sel_registerName("psn")) &&
		    (cand = ((Psn *(*)(id, SEL))objc_msgSend)(tile, sel_registerName("psn"))) &&
		    cand->high == psn.high && cand->low == psn.low)
			return 1;
	}
	return 0;
}

static void
restoreapps(void)
{
	CFArrayRef apps = runningapps(-2, 1, applicationtype, foregroundtype);
	id contents;
	CFIndex index;
	SEL selector;
	unsigned long long (*add)(id, SEL, CFTypeRef, unsigned long long, bool, bool, bool);

	if (!apps) return;
	contents = object(dock, "tiles");
	index = ((CFIndex (*)(id, SEL, id))objc_msgSend)(contents, sel_registerName("indexOfObjectIdenticalTo:"), object(dock, "separatorTile"));
	selector = sel_registerName("addProcessForASN:separatorIndex:updateDirect:atLaunch:isLocked:");
	add = (void *)objc_msgSend;
	for (CFIndex i = 0; i < CFArrayGetCount(apps); i++) {
		CFTypeRef app = CFArrayGetValueAtIndex(apps, i);
		if (!hastile(contents, app)) index = add(dock, selector, app, index, false, true, false);
	}
	CFRelease(apps);
}

static void emptywindow(void) { send(floorlayer(), "removeFromSuperlayer"); MSG1(void, dock, "setWindowCopy:", id, nil); originalorder(connection(), windowid(object(dock, "window")), 0, 0); }
static void fillwindow(void) { id w = object(dock, "window"); MSG2(void, object(w, "layer"), "insertSublayer:atIndex:", id, floorlayer(), unsigned int, 0); if (was_shown) originalorder(connection(), windowid(w), 1, 0); }
static int windowshown(void) { unsigned char s = 1; orderedin(connection(), windowid(object(dock, "window")), &s); return s; }

static void
publish(CGRect rect, int reason, int orientation)
{
	struct { float x, y, width, height; int reason, orientation; } data = {
		rect.origin.x, rect.origin.y, rect.size.width, rect.size.height, reason, orientation
	};
	originalbroadcast(0x4b1, &data, sizeof(data));
	originalrect(connection(), rect, reason, orientation);
}

static void clear_mask_state(void) { send(native_region, "release"); native_region = nil; captured_mask = 0; }

int
dock_lifecycle_retire(id bar, const char **error)
{
	unsigned i;
	uint32_t mask;
	CGRect rect;
	int reason, orientation;

	if (active) return 0;
	dock = bar;
	if (prepare(error)) return -1;
	was_shown = windowshown();
	native_orientation = (int)*(int64_t *)((char *)dock + ivar_getOffset(bar_orientation));
	native_rect = CGRectZero; native_reason = 0;
	readrect(connection(), &native_rect, &native_reason, &native_orientation);
	for (i = 0; i < NIMPORTS; i++)
		if (import_page_redirect(imports[i].slot, imports[i].replacement, NULL) != KERN_SUCCESS) {
			while (i--) import_page_write(imports[i].slot, imports[i].saved);
			return (*error = "cannot write Dock lifecycle import page"), -1;
		}
	if (getmask(connection(), &mask)) { *error = "cannot read Dock edge mask"; goto rollback; }
	MSG1(void, object(dock, "backgroundEventsController"), "setMaskWithCachedShape:", uint32_t, mask);
	pthread_mutex_lock(&mask_lock);
	if (!captured_mask) { pthread_mutex_unlock(&mask_lock); *error = "Dock edge region was not observed"; goto rollback; }
	if (originalmask(connection(), native_mask, native_region)) { pthread_mutex_unlock(&mask_lock); *error = "cannot clear Dock edge region"; goto rollback; }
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
	for (i = 0; i < NHOOKS; i++) installallocation(&hooks[i]);
	__atomic_store_n(&tiles, 0, __ATOMIC_RELAXED);
	__atomic_store_n(&regions, 0, __ATOMIC_RELAXED);
	__atomic_store_n(&rectangles, 0, __ATOMIC_RELAXED);
	__atomic_store_n(&active, 1, __ATOMIC_RELEASE);
	pthread_mutex_unlock(&mask_lock);
	cache(CGRectZero);
	emptywindow();
	return 0;

rollback:
	for (i = 0; i < NIMPORTS; i++) import_page_write(imports[i].slot, imports[i].saved);
	pthread_mutex_lock(&mask_lock);
	clear_mask_state();
	pthread_mutex_unlock(&mask_lock);
	return -1;
}

void
dock_lifecycle_restore(void)
{
	CGRect rect;
	int reason, orientation;

	if (!active) return;
	for (unsigned i = 0; i < NHOOKS; i++) method_setImplementation(hooks[i].method, hooks[i].original);
	pthread_mutex_lock(&mask_lock);
	rect = native_rect;
	pthread_mutex_unlock(&mask_lock);
	cache(rect);
	fillwindow();
	restoreapps();
	pthread_mutex_lock(&mask_lock);
	rect = native_rect; reason = native_reason; orientation = native_orientation;
	cache(rect);
	for (unsigned i = 0; i < NIMPORTS; i++) import_page_write(imports[i].slot, imports[i].saved);
	originalmask(connection(), native_mask, native_region);
	clear_mask_state();
	__atomic_store_n(&active, 0, __ATOMIC_RELEASE);
	pthread_mutex_unlock(&mask_lock);
	publish(rect, reason, orientation);
}

int dock_lifecycle_retired(void) { return active && !windowshown() && !object(dock, "windowCopy"); }
unsigned long dock_lifecycle_tiles(void) { return __atomic_load_n(&tiles, __ATOMIC_RELAXED); }
unsigned long dock_lifecycle_regions(void) { return __atomic_load_n(&regions, __ATOMIC_RELAXED); }
unsigned long dock_lifecycle_rectangles(void) { return __atomic_load_n(&rectangles, __ATOMIC_RELAXED); }
