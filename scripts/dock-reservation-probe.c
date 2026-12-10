/* Read the session's existing Dock reservation. No setter, injection or GUI
 * windows. */
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../src/objc.h"
#include "probe-helpers.h"

extern id NSStringFromRect(CGRect rect);

enum {
	POLICY_PROHIBITED = 2L,
	JSON_WRITE_PRETTY = 1UL
};

static const unsigned char expected_uuid[16] = { 0x99, 0x5b, 0xcb, 0xdd,
                                                 0x56, 0x56, 0x3d, 0x16,
                                                 0xbf, 0xa1, 0x0a, 0xb3,
                                                 0x57, 0xc2, 0xa1, 0x3e };
static const unsigned char current_uuid[16] = { 0x1a, 0xd2, 0x6a, 0xfb,
                                                0xb3, 0x13, 0x30, 0x86,
                                                0x95, 0xf0, 0x43, 0xfc,
                                                0x18, 0xb8, 0xfb, 0xca };

static int
fail(const char *m)
{
	fprintf(stderr, "ERROR: %s\n", m);
	return 1;
}

static id
displays(void)
{
	id out = MSG(id, CLS("NSMutableArray"), "array");
	id screens = MSG(id, CLS("NSScreen"), "screens");
	unsigned long i, n = mak4_count(screens);

	for (i = 0; i < n; i++) {
		id s = mak4_at(screens, i);
		id desc = MSG(id, s, "deviceDescription");
		id num = mak4_get(desc, "NSScreenNumber");
		id entry = MSG(id, CLS("NSMutableDictionary"), "dictionary");

		mak4_put(entry, "id", num ? num : mak4_integer(0));
		mak4_put(entry, "frame",
		         NSStringFromRect(MSG(CGRect, s, "frame")));
		mak4_put(entry, "visibleFrame",
		         NSStringFromRect(MSG(CGRect, s, "visibleFrame")));
		MSG1(void, out, "addObject:", id, entry);
	}
	return out;
}

int
main(void)
{
	void *pool = objc_autoreleasePoolPush();
	void *lib, *sym;
	Dl_info info = { 0 };
	unsigned char got[16];
	char hex[33];
	size_t i;
	uint32_t (*main_conn)(void);
	uint32_t reason = UINT32_MAX, orientation = UINT32_MAX;
	id app, before, after, rect_dict, root_dict, json;
	CGRect rect = CGRectNull;
	int rc = 0;

	app = MSG(id, CLS("NSApplication"), "sharedApplication");
	MSG1(BOOL, app, "setActivationPolicy:", long, POLICY_PROHIBITED);
	lib = dlopen("/System/Library/PrivateFrameworks/SkyLight.framework/"
	             "SkyLight",
	             RTLD_LAZY | RTLD_LOCAL);
	if (!lib) {
		rc = fail("SkyLight is unavailable");
		goto out;
	}
	sym = dlsym(lib, "SLSGetDockRectWithOrientation");
	if (!sym || !dladdr(sym, &info) ||
	    !probe_image_uuid(info.dli_fbase, got) ||
	    (memcmp(got, expected_uuid, 16) &&
	     memcmp(got, current_uuid, 16))) {
		rc = fail("SkyLight UUID does not match the analyzed image; "
		          "getter not called");
		goto out;
	}
	for (i = 0; i < 16; i++)
		snprintf(hex + i * 2, 3, "%02x", got[i]);
	main_conn = (uint32_t (*)(void))dlsym(lib, "SLSMainConnectionID");
	if (!main_conn)
		main_conn =
			(uint32_t (*)(void))dlsym(lib, "CGSMainConnectionID");
	if (!main_conn) {
		rc = fail("Main connection getter is unavailable");
		goto out;
	}
	before = displays();
	((void (*)(uint32_t, CGRect *, uint32_t *, uint32_t *))sym)(
		main_conn(), &rect, &reason, &orientation);
	if (CGRectIsNull(rect) || !isfinite(rect.origin.x) ||
	    !isfinite(rect.origin.y) || !isfinite(rect.size.width) ||
	    !isfinite(rect.size.height) || reason == UINT32_MAX ||
	    orientation == UINT32_MAX) {
		rc = fail("Dock rectangle getter did not return a valid "
		          "reply");
		goto out;
	}
	after = displays();
	rect_dict = MSG(id, CLS("NSMutableDictionary"), "dictionary");
	mak4_put(rect_dict, "x", mak4_number(rect.origin.x));
	mak4_put(rect_dict, "y", mak4_number(rect.origin.y));
	mak4_put(rect_dict, "width", mak4_number(rect.size.width));
	mak4_put(rect_dict, "height", mak4_number(rect.size.height));
	root_dict = MSG(id, CLS("NSMutableDictionary"), "dictionary");
	mak4_put(root_dict, "image_uuid", STR(hex));
	mak4_put(root_dict, "operation", STR("SLSGetDockRectWithOrientation"));
	mak4_put(root_dict, "rectangle", rect_dict);
	mak4_put(root_dict, "reason",
	         MSG1(id, CLS("NSNumber"), "numberWithUnsignedInt:", unsigned,
	              reason));
	mak4_put(root_dict, "orientation",
	         MSG1(id, CLS("NSNumber"), "numberWithUnsignedInt:", unsigned,
	              orientation));
	mak4_put(root_dict, "displays", after);
	mak4_put(root_dict, "visible_frames_unchanged",
	         mak4_boolean(MSG1(BOOL, before, "isEqual:", id, after)));
	json = MSG3(id, CLS("NSJSONSerialization"),
	            "dataWithJSONObject:options:error:", id, root_dict,
	            unsigned long, JSON_WRITE_PRETTY, id *, NULL);
	if (!json) {
		rc = fail("Cannot encode probe results");
		goto out;
	}
	fwrite(MSG(const void *, json, "bytes"), 1,
	       MSG(unsigned long, json, "length"), stdout);
	fputc('\n', stdout);
out:
	objc_autoreleasePoolPop(pool);
	return rc;
}
