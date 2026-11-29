/* Read the session's existing Dock reservation. No setter, injection or GUI windows. */
#import <AppKit/AppKit.h>
#include <dlfcn.h>
#include <math.h>
#include "probe-helpers.h"

static const unsigned char expectedUUID[16] = {
	0x99,0x5b,0xcb,0xdd,0x56,0x56,0x3d,0x16,0xbf,0xa1,0x0a,0xb3,0x57,0xc2,0xa1,0x3e
};
static const unsigned char currentUUID[16] = {
	0x1a,0xd2,0x6a,0xfb,0xb3,0x13,0x30,0x86,0x95,0xf0,0x43,0xfc,0x18,0xb8,0xfb,0xca
};
static int fail(const char *m) { fprintf(stderr, "ERROR: %s\n", m); return 1; }

static NSArray *displays(void) {
	NSMutableArray *out = [NSMutableArray new];
	for (NSScreen *s in NSScreen.screens)
		[out addObject:@{@"id": s.deviceDescription[@"NSScreenNumber"] ?: @0,
		    @"frame": NSStringFromRect(s.frame), @"visibleFrame": NSStringFromRect(s.visibleFrame)}];
	return out;
}

int main(void) {
	@autoreleasepool {
		void *lib, *sym;
		Dl_info info = {0};
		unsigned char got[16];
		char hex[33];
		size_t i;
		uint32_t (*mainConn)(void), reason = UINT32_MAX, orientation = UINT32_MAX;
		NSArray *before, *after;
		CGRect rect = CGRectNull;
		NSData *json;

		[NSApplication sharedApplication];
		[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
		if (!(lib = dlopen("/System/Library/PrivateFrameworks/SkyLight.framework/SkyLight", RTLD_LAZY | RTLD_LOCAL)))
			return fail("SkyLight is unavailable");
		sym = dlsym(lib, "SLSGetDockRectWithOrientation");
		if (!sym || !dladdr(sym, &info) || !probe_image_uuid(info.dli_fbase, got) ||
		    (memcmp(got, expectedUUID, 16) && memcmp(got, currentUUID, 16)))
			return fail("SkyLight UUID does not match the analyzed image; getter not called");
		for (i = 0; i < 16; i++)
			snprintf(hex + i * 2, 3, "%02x", got[i]);
		mainConn = (uint32_t (*)(void))dlsym(lib, "SLSMainConnectionID") ?: (uint32_t (*)(void))dlsym(lib, "CGSMainConnectionID");
		if (!mainConn) return fail("Main connection getter is unavailable");
		before = displays();
		((void (*)(uint32_t, CGRect *, uint32_t *, uint32_t *))sym)(mainConn(), &rect, &reason, &orientation);
		if (CGRectIsNull(rect) || !isfinite(rect.origin.x) || !isfinite(rect.origin.y) || !isfinite(rect.size.width) ||
		    !isfinite(rect.size.height) || reason == UINT32_MAX || orientation == UINT32_MAX)
			return fail("Dock rectangle getter did not return a valid reply");
		after = displays();
		json = [NSJSONSerialization dataWithJSONObject:@{
			@"image_uuid": @(hex), @"operation": @"SLSGetDockRectWithOrientation",
			@"rectangle": @{@"x": @(rect.origin.x), @"y": @(rect.origin.y), @"width": @(rect.size.width), @"height": @(rect.size.height)},
			@"reason": @(reason), @"orientation": @(orientation), @"displays": after,
			@"visible_frames_unchanged": @([before isEqual:after])
		} options:NSJSONWritingPrettyPrinted error:nil];
		if (!json) return fail("Cannot encode probe results");
		fwrite(json.bytes, 1, json.length, stdout); fputc('\n', stdout);
		return 0;
	}
}
