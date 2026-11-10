#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <mach-o/getsect.h>
#include <mach-o/loader.h>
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

struct hook {
	const char *class, *alternate, *selector, *encoding;
	IMP replacement, original;
	Method method;
};

struct import {
	const char *name;
	void *replacement, *original, *saved;
	void **slot;
};

static id refuseprocess(id, SEL, id, Psn, id, id, id);
static id refuseclone(id, SEL, id, id, Psn);
static id refusefile(id, SEL, id, Psn, id, id);
static id refusecopy(id, SEL, id);
static int maskregion(uint32_t cid, uint32_t mask, void *region);
static int publishrect(uint32_t cid, CGRect rect, int reason, int orientation);
static int broadcast(uint32_t code, const void *data, uint32_t size);
static int orderwindow(uint32_t cid, uint32_t wid, int place,
    uint32_t relative);
static int ordergroup(CFTypeRef transaction, uint32_t wid, int place,
    uint32_t relative);

static struct hook hooks[] = {
	{"DOCKProcessTile", NULL, "initWithDock:psn:url:bookmark:name:",
	 "@56@0:8@16{CPSProcessSerNum=II}24@32@40@48", (IMP)refuseprocess, NULL, NULL},
	{"DOCKProcessTile", NULL, "initWithDock:tile:psn:",
	 "@40@0:8@16@24{CPSProcessSerNum=II}32", (IMP)refuseclone, NULL, NULL},
	{"DOCKFileTile", NULL, "initWithDock:psn:url:bookmark:",
	 "@48@0:8@16{CPSProcessSerNum=II}24@32@40", (IMP)refusefile, NULL, NULL},
	{"DockWindowCopy", "Dock.DockWindowCopy", "initWithDock:",
	 "@24@0:8@16", (IMP)refusecopy, NULL, NULL},
};
static struct import imports[] = {
	{"CGSSetBackgroundEventMaskAndShape", (void *)maskregion,
	 NULL, NULL, NULL},
	{"SLSSetDockRectWithOrientation", (void *)publishrect,
	 NULL, NULL, NULL},
	{"CGSPostBroadcastNotification", (void *)broadcast,
	 NULL, NULL, NULL},
	{"CGSOrderWindow", (void *)orderwindow,
	 NULL, NULL, NULL},
	{"SLSTransactionOrderWindowGroup", (void *)ordergroup,
	 NULL, NULL, NULL}
};
static id dock;
static Ivar floor_layer, bar_rect, bar_orientation;
static uint32_t (*connection)(void);
static int (*getmask)(uint32_t, uint32_t *);
static id native_region;
static uint32_t native_mask;
static int captured_mask;
static pthread_mutex_t mask_lock = PTHREAD_MUTEX_INITIALIZER;
static int active;
static int was_shown;
static unsigned long tiles, regions, rectangles;
static Mask originalmask;
static PublishRect originalrect;
static Broadcast originalbroadcast;
static Order originalorder;
static OrderGroup originalgroup;
static int (*orderedin)(uint32_t, uint32_t, unsigned char *);
static void (*readrect)(uint32_t, CGRect *, int *, int *);
static CFArrayRef (*runningapps)(int, CFIndex, const void **, const void **);
static void (*asnparts)(CFTypeRef, unsigned int *, unsigned int *);
static const void **applicationtype, **foregroundtype;
static CGRect native_rect;
static int native_reason, native_orientation;

static void
cache(CGRect rect)
{
	memcpy((char *)dock + ivar_getOffset(bar_rect), &rect, sizeof(rect));
}

static void
send(id object, const char *selector)
{
	((void (*)(id, SEL))objc_msgSend)(object, sel_registerName(selector));
}

static id
object(id receiver, const char *selector)
{
	return ((id (*)(id, SEL))objc_msgSend)(receiver,
	    sel_registerName(selector));
}

static uint32_t
windowid(id window)
{
	return ((uint32_t (*)(id, SEL))objc_msgSend)(window,
	    sel_registerName("wid"));
}

static id
floorlayer(void)
{
	id layer;

	if (ivar_getTypeEncoding(floor_layer)[0] == '@')
		return object_getIvar(dock, floor_layer);
	/* A class-bound Swift existential stores the object before its witness. */
	memcpy(&layer, (char *)dock + ivar_getOffset(floor_layer), sizeof(layer));
	return layer;
}

static id
refuse(id self)
{
	dispatch_group_enter(mak4_calls());
	__atomic_add_fetch(&tiles, 1, __ATOMIC_RELAXED);
	send(self, "release");
	dispatch_group_leave(mak4_calls());
	return nil;
}

static id
refuseprocess(id self, SEL selector, id bar, Psn psn, id url, id bookmark,
    id name)
{
	(void)selector; (void)bar; (void)psn; (void)url; (void)bookmark; (void)name;
	return refuse(self);
}

static id
refuseclone(id self, SEL selector, id bar, id tile, Psn psn)
{
	(void)selector; (void)bar; (void)tile; (void)psn;
	return refuse(self);
}

static id
refusefile(id self, SEL selector, id bar, Psn psn, id url, id bookmark)
{
	(void)selector; (void)bar; (void)psn; (void)url; (void)bookmark;
	return refuse(self);
}

static id
refusecopy(id self, SEL selector, id bar)
{
	(void)selector; (void)bar;
	dispatch_group_enter(mak4_calls());
	send(self, "release");
	dispatch_group_leave(mak4_calls());
	return nil;
}

static int
maskregioncall(uint32_t cid, uint32_t mask, void *region)
{
	if (cid == connection()) {
		int suppress;

		pthread_mutex_lock(&mask_lock);
		send((id)region, "retain");
		send(native_region, "release");
		native_region = (id)region;
		native_mask = mask;
		captured_mask = 1;
		suppress = __atomic_load_n(&active, __ATOMIC_ACQUIRE);
		if (suppress)
			__atomic_add_fetch(&regions, 1, __ATOMIC_RELAXED);
		pthread_mutex_unlock(&mask_lock);
		if (suppress)
			return 0;
	}
	return originalmask(cid, mask, region);
}

static int
maskregion(uint32_t cid, uint32_t mask, void *region)
{
	int result;

	dispatch_group_enter(mak4_calls());
	result = maskregioncall(cid, mask, region);
	dispatch_group_leave(mak4_calls());
	return result;
}

static int
publishrectcall(uint32_t cid, CGRect rect, int reason, int orientation)
{
	if (__atomic_load_n(&active, __ATOMIC_ACQUIRE) && cid == connection()) {
		__atomic_add_fetch(&rectangles, 1, __ATOMIC_RELAXED);
		native_rect = rect;
		native_reason = reason;
		native_orientation = orientation;
		cache(CGRectZero);
		return 0;
	}
	return originalrect(cid, rect, reason, orientation);
}

static int
publishrect(uint32_t cid, CGRect rect, int reason, int orientation)
{
	int result;

	dispatch_group_enter(mak4_calls());
	result = publishrectcall(cid, rect, reason, orientation);
	dispatch_group_leave(mak4_calls());
	return result;
}

static int
broadcastcall(uint32_t code, const void *data, uint32_t size)
{
	if (__atomic_load_n(&active, __ATOMIC_ACQUIRE) && code == 0x4b1)
		return 0;
	return originalbroadcast(code, data, size);
}

static int
broadcast(uint32_t code, const void *data, uint32_t size)
{
	int result;

	dispatch_group_enter(mak4_calls());
	result = broadcastcall(code, data, size);
	dispatch_group_leave(mak4_calls());
	return result;
}

/* The Dock orders its strip in again when it finds the window ordered out. */
static int
orderwindowcall(uint32_t cid, uint32_t wid, int place, uint32_t relative)
{
	if (__atomic_load_n(&active, __ATOMIC_ACQUIRE) && place && cid == connection() &&
	    wid == windowid(object(dock, "window")))
		return 0;
	return originalorder(cid, wid, place, relative);
}

static int
orderwindow(uint32_t cid, uint32_t wid, int place, uint32_t relative)
{
	int result;

	dispatch_group_enter(mak4_calls());
	result = orderwindowcall(cid, wid, place, relative);
	dispatch_group_leave(mak4_calls());
	return result;
}

static int
ordergroupcall(CFTypeRef transaction, uint32_t wid, int place, uint32_t relative)
{
	if (__atomic_load_n(&active, __ATOMIC_ACQUIRE) && place &&
	    wid == windowid(object(dock, "window")))
		return 0;
	return originalgroup(transaction, wid, place, relative);
}

static int
ordergroup(CFTypeRef transaction, uint32_t wid, int place, uint32_t relative)
{
	int result;

	dispatch_group_enter(mak4_calls());
	result = ordergroupcall(transaction, wid, place, relative);
	dispatch_group_leave(mak4_calls());
	return result;
}

static void **
findslot(void *target)
{
	const struct mach_header_64 *header;
	unsigned long size, i;
	void **section;

	header = (const struct mach_header_64 *)_dyld_get_image_header(0);
	section = (void **)getsectiondata(header, "__DATA_CONST",
	    "__auth_got", &size);
	if (!section)
		return NULL;
	target = ptrauth_strip(target, ptrauth_key_asia);
	for (i = 0; i < size / sizeof(*section); i++)
		if (ptrauth_strip(section[i], ptrauth_key_asia) == target)
			return &section[i];
	return NULL;
}

Method
dock_method(Class cls, const char *selector, const char *encoding)
{
	Method method;

	method = class_getInstanceMethod(cls, sel_registerName(selector));
	return method && !strcmp(method_getTypeEncoding(method), encoding)
	    ? method : NULL;
}

id
dock_bar_retain(void)
{
	Class transaction = objc_getClass("DOCKInstallTransaction");
	Class bar_class = objc_getClass("DockBar");
	Class thread_class = objc_getClass("DockAnimationThread");
	id snapshot, rows, key, row, number, tile, bar = nil;
	unsigned long i, count;

	if (!dock_method(transaction, "dockContents", "@16@0:8") ||
	    !dock_method(transaction, "tileForIdentifer:", "@20@0:8i16") ||
	    !dock_method(bar_class, "animationThread", "@16@0:8") ||
	    !dock_method(thread_class, "delegate", "@16@0:8"))
		return nil;
	snapshot = MSG(id, transaction, "new");
	rows = object(snapshot, "dockContents");
	key = STR("id");
	count = MSG(unsigned long, rows, "count");
	for (i = 0; i < count; i++) {
		row = MSG1(id, rows, "objectAtIndex:", unsigned long, i);
		number = MSG1(id, row, "objectForKey:", id, key);
		if (!number)
			continue;
		tile = MSG1(id, snapshot, "tileForIdentifer:", int,
		    MSG(int, number, "intValue"));
		if (!dock_method(object_getClass(tile), "dock", "@16@0:8"))
			continue;
		bar = object(tile, "dock");
		if (object_getClass(bar) == bar_class &&
		    object(object(bar, "animationThread"), "delegate") == bar) {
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
	Class cls, window;
	unsigned int i;

	for (i = 0; i < sizeof(hooks) / sizeof(*hooks); i++) {
		cls = objc_getClass(hooks[i].class);
		if (!cls && hooks[i].alternate)
			cls = objc_getClass(hooks[i].alternate);
		hooks[i].method = dock_method(cls, hooks[i].selector, hooks[i].encoding);
		if (!hooks[i].method) {
			*error = hooks[i].selector;
			return -1;
		}
	}
	cls = object_getClass(dock);
	window = objc_getClass("WAWindow");
	if (!window)
		window = objc_getClass("Dock.WAWindow");
	floor_layer = class_getInstanceVariable(cls, "floorLayer");
	bar_rect = class_getInstanceVariable(cls, "fLastBarRect");
	bar_orientation = class_getInstanceVariable(cls, "barOrientation");
	if (!floor_layer || !bar_rect || !bar_orientation ||
	    (ivar_getTypeEncoding(floor_layer)[0] != '@' &&
	    ivar_getTypeEncoding(floor_layer)[0] != '\0') ||
	    !MSG1(BOOL, floorlayer(), "isKindOfClass:", Class,
	    objc_getClass("CALayer")) ||
	    strncmp(ivar_getTypeEncoding(bar_rect), "{CGRect=", 8) ||
	    strcmp(ivar_getTypeEncoding(bar_orientation), "q") ||
	    !dock_method(cls, "window", "@16@0:8") ||
	    !dock_method(cls, "windowCopy", "@16@0:8") ||
	    !dock_method(cls, "setWindowCopy:", "v24@0:8@16") ||
	    !dock_method(cls, "tiles", "@16@0:8") ||
	    !dock_method(cls, "separatorTile", "@16@0:8") ||
	    !dock_method(cls, "backgroundEventsController", "@16@0:8") ||
	    !dock_method(cls, "addProcessForASN:separatorIndex:updateDirect:atLaunch:isLocked:",
	    "Q44@0:8@16Q24B32B36B40") ||
	    !dock_method(window, "wid", "I16@0:8") ||
	    !dock_method(objc_getClass("BackgroundEventsController"),
	    "setMaskWithCachedShape:", "v20@0:8I16") ||
	    !windowid(object(dock, "window"))) {
		*error = "Dock window lifecycle contract unavailable";
		return -1;
	}
	for (i = 0; i < sizeof(imports) / sizeof(*imports); i++) {
		imports[i].original = dlsym(RTLD_DEFAULT, imports[i].name);
		if (!imports[i].original ||
		    !(imports[i].slot = findslot(imports[i].original))) {
			*error = "Dock lifecycle import unavailable";
			return -1;
		}
		imports[i].saved = *imports[i].slot;
	}
	originalmask = (Mask)imports[0].original;
	originalrect = (PublishRect)imports[1].original;
	originalbroadcast = (Broadcast)imports[2].original;
	originalorder = (Order)imports[3].original;
	originalgroup = (OrderGroup)imports[4].original;
	connection = dlsym(RTLD_DEFAULT, "CGSMainConnectionID");
	getmask = dlsym(RTLD_DEFAULT, "CGSGetBackgroundEventMask");
	orderedin = dlsym(RTLD_DEFAULT, "CGSWindowIsOrderedIn");
	readrect = dlsym(RTLD_DEFAULT, "SLSGetDockRectWithOrientation");
	runningapps = dlsym(RTLD_DEFAULT,
	    "_LSCopyMatchingApplicationsWithItems");
	asnparts = dlsym(RTLD_DEFAULT, "_LSASNExtractHighAndLowParts");
	applicationtype = dlsym(RTLD_DEFAULT, "_kLSApplicationTypeKey");
	foregroundtype = dlsym(RTLD_DEFAULT,
	    "_kLSApplicationForegroundTypeKey");
	if (!connection || !getmask || !readrect || !runningapps || !asnparts || !applicationtype ||
	    !foregroundtype ||
	    !orderedin) {
		*error = "Dock restoration symbols unavailable";
		return -1;
	}
	return 0;
}

/* Apps running since before retirement kept their tiles. */
static int
hastile(id contents, CFTypeRef app)
{
	Psn psn, *candidate;
	unsigned long count, i;
	id tile;

	asnparts(app, &psn.high, &psn.low);
	count = ((unsigned long (*)(id, SEL))objc_msgSend)(contents,
	    sel_registerName("count"));
	for (i = 0; i < count; i++) {
		tile = ((id (*)(id, SEL, unsigned long))objc_msgSend)(contents,
		    sel_registerName("objectAtIndex:"), i);
		if (!class_respondsToSelector(object_getClass(tile),
		    sel_registerName("psn")))
			continue;
		candidate = ((Psn *(*)(id, SEL))objc_msgSend)(tile,
		    sel_registerName("psn"));
		if (candidate && candidate->high == psn.high &&
		    candidate->low == psn.low)
			return 1;
	}
	return 0;
}

static void
restoreapps(void)
{
	CFArrayRef apps;
	CFIndex i, index;
	CFTypeRef app;
	id contents;
	unsigned long long (*add)(id, SEL, CFTypeRef, unsigned long long, bool, bool, bool);
	SEL selector;

	apps = runningapps(-2, 1, applicationtype, foregroundtype);
	if (!apps)
		return;
	contents = object(dock, "tiles");
	index = ((CFIndex (*)(id, SEL, id))objc_msgSend)(contents,
	    sel_registerName("indexOfObjectIdenticalTo:"), object(dock, "separatorTile"));
	selector = sel_registerName("addProcessForASN:separatorIndex:updateDirect:atLaunch:isLocked:");
	add = (void *)objc_msgSend;
	for (i = 0; i < CFArrayGetCount(apps); i++) {
		app = CFArrayGetValueAtIndex(apps, i);
		if (!hastile(contents, app))
			index = add(dock, selector, app, index, false, true, false);
	}
	CFRelease(apps);
}

static void
emptywindow(void)
{
	send(floorlayer(), "removeFromSuperlayer");
	MSG1(void, dock, "setWindowCopy:", id, nil);
	originalorder(connection(), windowid(object(dock, "window")), 0, 0);
}

static void
fillwindow(void)
{
	id window = object(dock, "window");

	MSG2(void, object(window, "layer"), "insertSublayer:atIndex:",
	    id, floorlayer(), unsigned int, 0);
	if (was_shown)
		originalorder(connection(), windowid(window), 1, 0);
}

static int
windowshown(void)
{
	unsigned char shown = 1;

	orderedin(connection(), windowid(object(dock, "window")), &shown);
	return shown;
}

static void
publish(CGRect rect, int reason, int orientation)
{
	struct { float x, y, width, height; int reason, orientation; } data;

	data.x = rect.origin.x;
	data.y = rect.origin.y;
	data.width = rect.size.width;
	data.height = rect.size.height;
	data.reason = reason;
	data.orientation = orientation;
	originalbroadcast(0x4b1, &data, sizeof(data));
	originalrect(connection(), rect, reason, orientation);
}

int
dock_lifecycle_retire(id bar, const char **error)
{
	unsigned int i;
	void *value;
	CGRect rect;
	int reason, orientation;

	if (active)
		return 0;
	dock = bar;
	if (prepare(error))
		return -1;
	was_shown = windowshown();
	native_orientation = (int)*(int64_t *)((char *)dock +
	    ivar_getOffset(bar_orientation));
	native_rect = CGRectZero;
	native_reason = 0;
	readrect(connection(), &native_rect, &native_reason, &native_orientation);
	for (i = 0; i < sizeof(imports) / sizeof(*imports); i++) {
		value = ptrauth_sign_unauthenticated(ptrauth_strip(
		    imports[i].replacement, ptrauth_key_asia),
		    ptrauth_key_asia, imports[i].slot);
		if (import_page_write(imports[i].slot, value) !=
		    KERN_SUCCESS) {
			while (i--)
				import_page_write(imports[i].slot,
				    imports[i].saved);
			*error = "cannot write Dock lifecycle import page";
			return -1;
		}
	}
	{
		uint32_t mask;

		if (getmask(connection(), &mask)) {
			*error = "cannot read Dock edge mask";
			goto rollback;
		}
		MSG1(void, object(dock, "backgroundEventsController"),
		    "setMaskWithCachedShape:", uint32_t, mask);
	}
	pthread_mutex_lock(&mask_lock);
	if (!captured_mask) {
		pthread_mutex_unlock(&mask_lock);
		*error = "Dock edge region was not observed";
		goto rollback;
	}
	if (originalmask(connection(), 0, NULL)) {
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
	for (i = 0; i < sizeof(hooks) / sizeof(*hooks); i++)
		hooks[i].original = method_setImplementation(hooks[i].method,
		    hooks[i].replacement);
	__atomic_store_n(&tiles, 0, __ATOMIC_RELAXED);
	__atomic_store_n(&regions, 0, __ATOMIC_RELAXED);
	__atomic_store_n(&rectangles, 0, __ATOMIC_RELAXED);
	__atomic_store_n(&active, 1, __ATOMIC_RELEASE);
	pthread_mutex_unlock(&mask_lock);
	cache(CGRectZero);
	emptywindow();
	return 0;

rollback:
	for (i = 0; i < sizeof(imports) / sizeof(*imports); i++)
		import_page_write(imports[i].slot, imports[i].saved);
	pthread_mutex_lock(&mask_lock);
	send(native_region, "release");
	native_region = nil;
	captured_mask = 0;
	pthread_mutex_unlock(&mask_lock);
	return -1;
}

void
dock_lifecycle_restore(void)
{
	unsigned int i;

	if (!active)
		return;
	for (i = 0; i < sizeof(hooks) / sizeof(*hooks); i++)
		method_setImplementation(hooks[i].method, hooks[i].original);
	cache(native_rect);
	fillwindow();
	restoreapps();
	pthread_mutex_lock(&mask_lock);
	cache(native_rect);
	for (i = 0; i < sizeof(imports) / sizeof(*imports); i++)
		import_page_write(imports[i].slot, imports[i].saved);
	originalmask(connection(), native_mask, native_region);
	send(native_region, "release");
	native_region = nil;
	captured_mask = 0;
	__atomic_store_n(&active, 0, __ATOMIC_RELEASE);
	pthread_mutex_unlock(&mask_lock);
	publish(native_rect, native_reason, native_orientation);
}

int
dock_lifecycle_retired(void)
{
	return active && !windowshown() && !object(dock, "windowCopy");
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
