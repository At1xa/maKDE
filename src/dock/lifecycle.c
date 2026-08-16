#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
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

#include "import-page.h"
#include "lifecycle.h"

typedef struct { unsigned int high, low; } Psn;
typedef int (*Mask)(uint32_t, uint32_t, void *);
typedef int (*PublishRect)(uint32_t, CGRect, int, int);
typedef int (*Broadcast)(uint32_t, const void *, uint32_t);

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
	 NULL, NULL, NULL}
};
static intptr_t image_slide;
static int active;
static unsigned long tiles, regions, rectangles;
static Mask originalmask;
static PublishRect originalrect;
static Broadcast originalbroadcast;
static void (*readrect)(uint32_t, CGRect *, int *, int *);
static CFArrayRef (*runningapps)(int, CFIndex, const void **, const void **);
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
refuseprocess(id self, SEL selector, Psn psn, id url, id bookmark,
    id name, unsigned char processname)
{
	(void)selector, (void)psn, (void)url, (void)bookmark;
	(void)name, (void)processname;
	return refuse(self);
}

static id
refuseclone(id self, SEL selector, id tile, Psn psn)
{
	(void)selector, (void)tile, (void)psn;
	return refuse(self);
}

static id
refusefile(id self, SEL selector, Psn psn, id url, id bookmark)
{
	(void)selector, (void)psn, (void)url, (void)bookmark;
	return refuse(self);
}

static id
refusecopy(id self, SEL selector)
{
	(void)selector;
	send(self, "release");
	return nil;
}

static int
maskregion(uint32_t cid, uint32_t mask, void *region)
{
	if (active && cid == connection()) {
		regions++;
		return 0;
	}
	return originalmask(cid, mask, region);
}

static int
publishrect(uint32_t cid, CGRect rect, int reason, int orientation)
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
broadcast(uint32_t code, const void *data, uint32_t size)
{
	if (active && code == 0x4b1)
		return 0;
	return originalbroadcast(code, data, size);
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
	if (!method("Dock.WALayerKitWindow",
	    "initWithFrame:connection:display:tags:level:",
	    "@68@0:8{CGRect={CGPoint=dd}{CGSize=dd}}16I48I52Q56i64",
	    0x100222a10) || !method("Dock.WAWindow", "wid", "I16@0:8",
	    0x1001b1a1c) || !method("Dock.WALayerKitWindow", "dealloc",
	    "v16@0:8", 0x100222ae0)) {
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
	readrect = dlsym(RTLD_DEFAULT, "SLSGetDockRectWithOrientation");
	runningapps = dlsym(RTLD_DEFAULT,
	    "_LSCopyMatchingApplicationsWithItems");
	applicationtype = dlsym(RTLD_DEFAULT, "_kLSApplicationTypeKey");
	foregroundtype = dlsym(RTLD_DEFAULT,
	    "_kLSApplicationForegroundTypeKey");
	if (!readrect || !runningapps || !applicationtype || !foregroundtype ||
	    !dlsym(RTLD_DEFAULT, "CGSSetWindowProperty") ||
	    !dlsym(RTLD_DEFAULT, "CGSOrderWindow") ||
	    !dlsym(RTLD_DEFAULT, "SLSWindowSetTrustedForObscuring")) {
		*error = "Dock restoration symbols unavailable";
		return -1;
	}
	return 0;
}

static void
restoreapps(void)
{
	CFArrayRef apps;
	CFIndex i, index;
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
	for (i = 0; i < CFArrayGetCount(apps); i++)
		index = add(CFArrayGetValueAtIndex(apps, i), index, 0, 1);
	CFRelease(apps);
}

static void
destroywindows(void)
{
	id old;

	send(get(0x1003ec268), "removeFromSuperlayer");
	old = get(0x1003ec260);
	*(id *)address(0x1003ec260) = nil;
	send(old, "release");
	old = get(0x1003ec258);
	*(id *)address(0x1003ec258) = nil;
	send(old, "release");
}

static void
createwindow(void)
{
	id window, layer, collection;
	uint32_t cid, display, wid;
	CGRect frame;
	int (*property)(uint32_t, uint32_t, CFStringRef, CFStringRef);
	int (*order)(uint32_t, uint32_t, int, uint32_t);
	int (*trusted)(uint32_t, int);

	cid = connection();
	display = *(uint32_t *)address(0x1003ebf3c);
	frame = *(CGRect *)address(0x1003ebfe8);
	window = object((id)objc_getClass("Dock.WALayerKitWindow"), "alloc");
	window = ((id (*)(id, SEL, CGRect, uint32_t, uint32_t, uint64_t,
	    int))objc_msgSend)(window, sel_registerName(
	    "initWithFrame:connection:display:tags:level:"), frame, cid,
	    display, 0x20000000000ULL, 20);
	*(id *)address(0x1003ec258) = window;
	layer = object(window, "layer");
	((void (*)(id, SEL, unsigned char))objc_msgSend)(layer,
	    sel_registerName("setAllowsGroupBlending:"), 0);
	((void (*)(id, SEL, id, unsigned int))objc_msgSend)(layer,
	    sel_registerName("insertSublayer:atIndex:"), get(0x1003ec268), 0);
	wid = windowid(window);
	property = dlsym(RTLD_DEFAULT, "CGSSetWindowProperty");
	order = dlsym(RTLD_DEFAULT, "CGSOrderWindow");
	trusted = dlsym(RTLD_DEFAULT, "SLSWindowSetTrustedForObscuring");
	property(cid, wid, CFSTR("kCGSWindowTitle"), CFSTR("Dock"));
	trusted(wid, 1);
	collection = get(0x1003ec2a8);
	((void (*)(id, SEL, uint32_t, uint32_t))objc_msgSend)(collection,
	    sel_registerName("addWindow:usingConnection:"), wid, cid);
	order(cid, wid, 1, 0);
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
	destroywindows();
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
	if (!get(0x1003ec258))
		createwindow();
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
	return active && !get(0x1003ec258) && !get(0x1003ec260);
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
