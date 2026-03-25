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
#include "import-page.h"
#include "lifecycle.h"

typedef struct { unsigned int high, low; } Psn;
typedef int (*Mask)(uint32_t, uint32_t, void *);
typedef int (*PublishRect)(uint32_t, CGRect, int, int);
typedef int (*Broadcast)(uint32_t, const void *, uint32_t);
typedef int (*Order)(uint32_t, uint32_t, int, uint32_t);
typedef int (*OrderGroup)(CFTypeRef, uint32_t, int, uint32_t);

struct hook {
	const char *class, *selector, *encoding;
	uintptr_t address;
	uint32_t words[4];
	IMP replacement, original;
	Method method;
};

struct import {
	const char *name;
	void *replacement, *original, *saved;
	void **slot;
};

static id refuseprocess(id self, SEL selector, Psn psn, id url, id bookmark,
    id name, unsigned char processname);
static id refuseclone(id self, SEL selector, id tile, Psn psn);
static id refusefile(id self, SEL selector, Psn psn, id url, id bookmark);
static id refusecopy(id self, SEL selector);
static int maskregion(uint32_t cid, uint32_t mask, void *region);
static int publishrect(uint32_t cid, CGRect rect, int reason, int orientation);
static int broadcast(uint32_t code, const void *data, uint32_t size);
static int orderwindow(uint32_t cid, uint32_t wid, int place,
    uint32_t relative);
static int ordergroup(CFTypeRef transaction, uint32_t wid, int place,
    uint32_t relative);

static struct hook hooks[] = {
	{"DOCKProcessTile", "initWithPSN:url:bookmark:name:useProcessName:",
	 "@52@0:8{CPSProcessSerNum=II}16@24@32@40B48", 0x10005d6b4,
	 {0xd503237f, 0xd10283ff, 0xa9046ffc, 0xa90567fa},
	 (IMP)refuseprocess, NULL, NULL},
	{"DOCKProcessTile", "initWithTile:psn:",
	 "@32@0:8@16{CPSProcessSerNum=II}24", 0x10005dae8,
	 {0xd503237f, 0xd10103ff, 0xa90157f6, 0xa9024ff4},
	 (IMP)refuseclone, NULL, NULL},
	{"DOCKFileTile", "initWithPSN:url:bookmark:",
	 "@40@0:8{CPSProcessSerNum=II}16@24@32", 0x10005bac0,
	 {0xd503237f, 0xa9bd57f6, 0xa9014ff4, 0xa9027bfd},
	 (IMP)refusefile, NULL, NULL},
	{"Dock.DockWindowCopy", "init", "@16@0:8", 0x10019b85c,
	 {0xd503237f, 0xa9be4ff4, 0xa9017bfd, 0x910043fd},
	 (IMP)refusecopy, NULL, NULL}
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
static intptr_t image_slide;
static int active;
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

static void *
address(uintptr_t value)
{
	return (void *)(value + image_slide);
}

static id
get(uintptr_t value)
{
	return *(id *)address(value);
}

static uint32_t
connection(void)
{
	return *(uint32_t *)address(0x1003ebee0);
}

static void
cache(CGRect rect, int reason, int orientation)
{
	*(CGRect *)address(0x1003e2cb8) = rect;
	*(int *)address(0x1003d374c) = reason;
	*(int *)address(0x1003d3750) = orientation;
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
refuse(id self)
{
	tiles++;
	send(self, "release");
	return nil;
}

static id
refuseprocesscall(id self, SEL selector, Psn psn, id url, id bookmark,
    id name, unsigned char processname)
{
	(void)selector, (void)psn, (void)url, (void)bookmark;
	(void)name, (void)processname;
	return refuse(self);
}

static id
refuseprocess(id self, SEL selector, Psn psn, id url, id bookmark,
    id name, unsigned char processname)
{
	id result;

	dispatch_group_enter(mak4_calls());
	result = refuseprocesscall(self, selector, psn, url, bookmark, name, processname);
	dispatch_group_leave(mak4_calls());
	return result;
}

static id
refuseclonecall(id self, SEL selector, id tile, Psn psn)
{
	(void)selector, (void)tile, (void)psn;
	return refuse(self);
}

static id
refuseclone(id self, SEL selector, id tile, Psn psn)
{
	id result;

	dispatch_group_enter(mak4_calls());
	result = refuseclonecall(self, selector, tile, psn);
	dispatch_group_leave(mak4_calls());
	return result;
}

static id
refusefilecall(id self, SEL selector, Psn psn, id url, id bookmark)
{
	(void)selector, (void)psn, (void)url, (void)bookmark;
	return refuse(self);
}

static id
refusefile(id self, SEL selector, Psn psn, id url, id bookmark)
{
	id result;

	dispatch_group_enter(mak4_calls());
	result = refusefilecall(self, selector, psn, url, bookmark);
	dispatch_group_leave(mak4_calls());
	return result;
}

static id
refusecopycall(id self, SEL selector)
{
	(void)selector;
	send(self, "release");
	return nil;
}

static id
refusecopy(id self, SEL selector)
{
	id result;

	dispatch_group_enter(mak4_calls());
	result = refusecopycall(self, selector);
	dispatch_group_leave(mak4_calls());
	return result;
}

static int
maskregioncall(uint32_t cid, uint32_t mask, void *region)
{
	if (active && cid == connection()) {
		regions++;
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
	if (active && cid == connection()) {
		rectangles++;
		native_rect = rect;
		native_reason = reason;
		native_orientation = orientation;
		cache(CGRectZero, 0, orientation);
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
	if (active && code == 0x4b1)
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
	if (active && place && cid == connection() &&
	    wid == windowid(get(0x1003ec258)))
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

/* Showing the Dock (0x100071c40) orders the strip in through a transaction. */
static int
ordergroupcall(CFTypeRef transaction, uint32_t wid, int place, uint32_t relative)
{
	if (active && place && wid == windowid(get(0x1003ec258)))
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

static int
method(const char *class, const char *selector, const char *encoding,
    uintptr_t entry)
{
	Method m;

	m = class_getInstanceMethod(objc_getClass(class),
	    sel_registerName(selector));
	return m && !strcmp(method_getTypeEncoding(m), encoding) &&
	    ptrauth_strip(method_getImplementation(m), ptrauth_key_asia) ==
	    address(entry);
}

static int
prepare(const char **error)
{
	unsigned int i;

	for (i = 0; i < sizeof(hooks) / sizeof(*hooks); i++) {
		if (!method(hooks[i].class, hooks[i].selector,
		    hooks[i].encoding, hooks[i].address) ||
		    memcmp(address(hooks[i].address), hooks[i].words,
		    sizeof(hooks[i].words))) {
			*error = "Dock lifecycle method differs from "
			    "admitted build";
			return -1;
		}
		hooks[i].method = class_getInstanceMethod(
		    objc_getClass(hooks[i].class),
		    sel_registerName(hooks[i].selector));
	}
	if (!method("Dock.WAWindow", "wid", "I16@0:8", 0x1001b1a1c) ||
	    !get(0x1003ec258)) {
		*error = "Dock window lifecycle differs from admitted build";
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
	orderedin = dlsym(RTLD_DEFAULT, "CGSWindowIsOrderedIn");
	readrect = dlsym(RTLD_DEFAULT, "SLSGetDockRectWithOrientation");
	runningapps = dlsym(RTLD_DEFAULT,
	    "_LSCopyMatchingApplicationsWithItems");
	asnparts = dlsym(RTLD_DEFAULT, "_LSASNExtractHighAndLowParts");
	applicationtype = dlsym(RTLD_DEFAULT, "_kLSApplicationTypeKey");
	foregroundtype = dlsym(RTLD_DEFAULT,
	    "_kLSApplicationForegroundTypeKey");
	if (!readrect || !runningapps || !asnparts || !applicationtype ||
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
	uintptr_t (*add)(CFTypeRef, uintptr_t, int, unsigned long);

	apps = runningapps(-2, 1, applicationtype, foregroundtype);
	if (!apps)
		return;
	contents = get(0x1003ec0d0);
	index = ((CFIndex (*)(id, SEL, id))objc_msgSend)(contents,
	    sel_registerName("indexOfObjectIdenticalTo:"), get(0x1003ec0a8));
	add = ptrauth_sign_unauthenticated(address(0x1000174d8),
	    ptrauth_key_function_pointer, 0);
	for (i = 0; i < CFArrayGetCount(apps); i++) {
		app = CFArrayGetValueAtIndex(apps, i);
		if (!hastile(contents, app))
			index = add(app, index, 0, 1);
	}
	CFRelease(apps);
}

/*
 * The Dock's Space transitions unwrap the strip window (0x1001dc6cc traps on
 * nil), so the window object stays: emptied and ordered out.
 */
static void
emptywindow(void)
{
	id copy;

	send(get(0x1003ec268), "removeFromSuperlayer");
	copy = get(0x1003ec260);
	*(id *)address(0x1003ec260) = nil;
	send(copy, "release");
	originalorder(connection(), windowid(get(0x1003ec258)), 0, 0);
}

static void
fillwindow(void)
{
	id window;

	window = get(0x1003ec258);
	((void (*)(id, SEL, id, unsigned int))objc_msgSend)(object(window,
	    "layer"), sel_registerName("insertSublayer:atIndex:"),
	    get(0x1003ec268), 0);
	originalorder(connection(), windowid(window), 1, 0);
}

static int
windowshown(void)
{
	unsigned char shown = 1;

	orderedin(connection(), windowid(get(0x1003ec258)), &shown);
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
dock_lifecycle_retire(intptr_t slide, const char **error)
{
	unsigned int i;
	void *value;
	CGRect rect;
	int reason, orientation;

	if (active)
		return 0;
	image_slide = slide;
	if (prepare(error))
		return -1;
	native_rect = *(CGRect *)address(0x1003e2cb8);
	native_reason = *(int *)address(0x1003d374c);
	native_orientation = *(int *)address(0x1003d3750);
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
	if (originalmask(connection(), 0, NULL)) {
		*error = "cannot clear Dock edge region";
		goto rollback;
	}
	publish(CGRectZero, 0, *(int *)address(0x1003d3750));
	rect = CGRectNull;
	readrect(connection(), &rect, &reason, &orientation);
	if (!CGRectEqualToRect(rect, CGRectZero)) {
		originalmask(connection(),
		    *(uint32_t *)address(0x1003d3778),
		    *(void **)address(0x1003d3770));
		publish(*(CGRect *)address(0x1003e2cb8),
		    *(int *)address(0x1003d374c),
		    *(int *)address(0x1003d3750));
		*error = "cannot clear Dock geometry";
		goto rollback;
	}
	for (i = 0; i < sizeof(hooks) / sizeof(*hooks); i++)
		hooks[i].original = method_setImplementation(hooks[i].method,
		    hooks[i].replacement);
	tiles = regions = rectangles = 0;
	active = 1;
	cache(CGRectZero, 0, native_orientation);
	emptywindow();
	return 0;

rollback:
	for (i = 0; i < sizeof(imports) / sizeof(*imports); i++)
		import_page_write(imports[i].slot, imports[i].saved);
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
	cache(native_rect, native_reason, native_orientation);
	fillwindow();
	restoreapps();
	active = 0;
	cache(native_rect, native_reason, native_orientation);
	for (i = 0; i < sizeof(imports) / sizeof(*imports); i++)
		import_page_write(imports[i].slot, imports[i].saved);
	originalmask(connection(), *(uint32_t *)address(0x1003d3778),
	    *(void **)address(0x1003d3770));
	publish(native_rect, native_reason, native_orientation);
}

int
dock_lifecycle_retired(void)
{
	return active && !windowshown() && !get(0x1003ec260);
}

unsigned long
dock_lifecycle_tiles(void)
{
	return tiles;
}

unsigned long
dock_lifecycle_regions(void)
{
	return regions;
}

unsigned long
dock_lifecycle_rectangles(void)
{
	return rectangles;
}
