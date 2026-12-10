#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../src/objc.h"
#include "probe-helpers.h"

static intptr_t slide;
static uint32_t previous;

static int
visible(uint32_t wid)
{
	CFArrayRef windows;
	CFIndex i;
	int number, found = 0;

	if (!wid)
		return 0;
	windows = CGWindowListCopyWindowInfo(kCGWindowListOptionOnScreenOnly,
	                                     kCGNullWindowID);
	for (i = 0; windows && i < CFArrayGetCount(windows); i++) {
		CFNumberGetValue(CFDictionaryGetValue(
					 CFArrayGetValueAtIndex(windows, i),
					 kCGWindowNumber),
		                 kCFNumberIntType, &number);
		if ((uint32_t)number == wid)
			found = 1;
	}
	if (windows)
		CFRelease(windows);
	return found;
}

static int
tilecount(id bar, int pid)
{
	struct psn {
		unsigned int high, low;
	} psn, *cand;
	int (*getpsn)(int, void *) = dlsym(RTLD_DEFAULT, "GetProcessForPID");
	id contents;
	unsigned long i, n;
	int found = 0;

	if (!getpsn || getpsn(pid, &psn))
		return -1;
	contents = bar ? MSG(id, bar, "tiles") : nil;
	n = contents ? mak4_count(contents) : 0;
	for (i = 0; i < n; i++) {
		id tile = ((id (*)(id, SEL, unsigned long))objc_msgSend)(
			contents, sel_registerName("objectAtIndex:"), i);

		if (!class_respondsToSelector(object_getClass(tile),
		                              sel_registerName("psn")))
			continue;
		cand = ((struct psn * (*)(id, SEL))
		                objc_msgSend)(tile, sel_registerName("psn"));
		if (cand && !memcmp(cand, &psn, sizeof(psn)))
			found++;
	}
	return found;
}

static id
read_floor(id bar)
{
	Ivar fl_iv = bar ? class_getInstanceVariable(object_getClass(bar),
	                                             "floorLayer") :
	                   NULL;
	id floor = nil;

	if (fl_iv)
		memcpy(&floor, (const char *)bar + ivar_getOffset(fl_iv),
		       sizeof(floor));
	return floor;
}

static int
rect_is_zero(id bar)
{
	Ivar iv = bar ? class_getInstanceVariable(object_getClass(bar),
	                                          "fLastBarRect") :
	                NULL;
	CGRect r = CGRectNull;

	if (!iv)
		return 0;
	memcpy(&r, (const char *)bar + ivar_getOffset(iv), sizeof(r));
	return CGRectEqualToRect(r, CGRectZero);
}

static uint32_t
read_mask(void)
{
	uint32_t (*conn_fn)(void) = dlsym(RTLD_DEFAULT, "CGSMainConnectionID");
	int (*mask_fn)(uint32_t, uint32_t *) =
		dlsym(RTLD_DEFAULT, "CGSGetBackgroundEventMask");
	uint32_t mask = 0;

	if (conn_fn && mask_fn)
		mask_fn(conn_fn(), &mask);
	return mask;
}

static CFDataRef
receive(CFMessagePortRef port, SInt32 message, CFDataRef data, void *info)
{
	const char *cmd = (const char *)CFDataGetBytePtr(data);
	const char *error = NULL;
	char report[512];
	int status = 0, length, pid, found = -1;
	void (*unfair_lock)(void *) =
		dlsym(RTLD_DEFAULT, "os_unfair_lock_lock");
	void (*unfair_unlock)(void *) =
		dlsym(RTLD_DEFAULT, "os_unfair_lock_unlock");
	void *lock = (void *)(0x100329c18ULL + slide);
	id bar, window, copy, floor, tiles;
	unsigned long tcount;
	uint32_t current = 0, mask;

	(void)port;
	(void)message;
	(void)info;
	if (!CFDataGetLength(data) || cmd[CFDataGetLength(data) - 1])
		return NULL;
	if (!unfair_lock || !unfair_unlock)
		return NULL;
	unfair_lock(lock);
	bar = *(id *)(0x100329ba8ULL + slide);
	window = bar ? MSG(id, bar, "window") : nil;
	copy = bar ? MSG(id, bar, "windowCopy") : nil;
	floor = read_floor(bar);
	tiles = bar ? MSG(id, bar, "tiles") : nil;
	tcount = tiles ? mak4_count(tiles) : 0;
	if (window)
		current = ((uint32_t (*)(id, SEL))objc_msgSend)(
			window, sel_registerName("wid"));
	if (!strcmp(cmd, "remember"))
		previous = current;
	else if (!strcmp(cmd, "copy") && !copy) {
		id c = MSG(id, CLS("DockWindowCopy"), "new");

		found = c != nil;
		MSG(void, c, "release");
	} else if (sscanf(cmd, "tile:%d", &pid) == 1 && pid > 0)
		found = tilecount(bar, pid);
	else if (strcmp(cmd, "status")) {
		status = 1;
		error = "expected remember, copy, tile:PID or status";
	}
	mask = read_mask();
	length = snprintf(report + 1, sizeof(report) - 1,
	                  "%s window=%p floor=%p copy=%p tiles=%lu current=%u "
	                  "current_visible=%d previous=%u previous_visible=%d "
	                  "mask=0x%x found=%d cached_zero=%d %s\n",
	                  status ? "ERROR:" : "PASS:", (void *)window,
	                  (void *)floor, (void *)copy, tcount, current,
	                  visible(current), previous, visible(previous), mask,
	                  found, rect_is_zero(bar), error ? error : "");
	unfair_unlock(lock);
	report[0] = (char)status;
	return CFDataCreate(NULL, (const UInt8 *)report, length + 1);
}

static void
listen(void *unused)
{
	static const unsigned char want[16] = { 0xc5, 0x39, 0x75, 0xb1,
	                                        0x29, 0x56, 0x3e, 0xd4,
	                                        0xb6, 0x99, 0xd4, 0xce,
	                                        0x2e, 0x6a, 0x60, 0x2c };
	unsigned char got[16];
	Dl_info image;
	const char *base;
	char name[192];
	size_t length;
	CFStringRef portname;
	CFMessagePortRef port;
	CFRunLoopSourceRef source;

	(void)unused;
	if (!probe_image_uuid(_dyld_get_image_header(0), got) ||
	    memcmp(got, want, 16))
		return;
	slide = _dyld_get_image_vmaddr_slide(0);
	if (!dladdr((void *)listen, &image) || !image.dli_fname)
		return;
	base = strrchr(image.dli_fname, '/');
	base = base ? base + 1 : image.dli_fname;
	length = strlen(base);
	if (length <= 6 || strcmp(base + length - 6, ".dylib"))
		return;
	snprintf(name, sizeof(name), "org.mak4.%.*s", (int)length - 6, base);
	portname =
		CFStringCreateWithCString(NULL, name, kCFStringEncodingUTF8);
	port = CFMessagePortCreateLocal(NULL, portname, receive, NULL, NULL);
	CFRelease(portname);
	if (!port)
		return;
	source = CFMessagePortCreateRunLoopSource(NULL, port, 0);
	CFRunLoopAddSource(CFRunLoopGetMain(), source, kCFRunLoopCommonModes);
	CFRelease(source);
}

__attribute__((constructor)) static void
start(void)
{
	dispatch_async_f(dispatch_get_main_queue(), NULL, listen);
}
