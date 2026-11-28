#include <CoreFoundation/CoreFoundation.h>
#include <dlfcn.h>
#include <mach-o/loader.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../menubar/skylight-build.h"
#include "window-spaces.h"

typedef CFArrayRef (*Spaces)(uint32_t, uint32_t, CFArrayRef);
typedef CFArrayRef (*SpaceWindows)(uint32_t, uint32_t, CFArrayRef, uint32_t, uint64_t *, uint64_t *);
typedef uint32_t (*Connection)(void);

static void *skylight_symbol(const char *name) { void *s = dlsym(RTLD_DEFAULT, name); return mak4_skylight_build(s) ? s : NULL; }

static Connection main_connection(void) {
	static Connection conn;
	static int looked;
	if (!looked) { conn = (Connection)skylight_symbol("SLSMainConnectionID"); looked = 1; }
	return conn;
}

static CFArrayRef single_number_array(CFNumberType type, const void *value) {
	CFNumberRef num = CFNumberCreate(NULL, type, value);
	CFArrayRef arr = num ? CFArrayCreate(NULL, (const void **)&num, 1, &kCFTypeArrayCallBacks) : NULL;
	if (num) CFRelease(num);
	return arr;
}

CFArrayRef mak4_window_spaces(uint32_t window) {
	static Spaces spaces;
	static int looked;
	Connection conn = main_connection();
	CFArrayRef q, res;
	if (!looked) { spaces = (Spaces)skylight_symbol("SLSCopySpacesForWindows"); looked = 1; }
	if (!spaces || !conn) { fprintf(stderr, "window-spaces: SkyLight lacks SLSCopySpacesForWindows\n"); return NULL; }
	q = single_number_array(kCFNumberSInt32Type, &window);
	res = q ? spaces(conn(), 7, q) : NULL;
	if (q) CFRelease(q);
	if (!res) fprintf(stderr, "window-spaces: no Spaces for window %u\n", window);
	return res;
}

CFArrayRef mak4_space_window_ids(uint64_t space) {
	static SpaceWindows windows;
	static int looked;
	Connection conn = main_connection();
	CFArrayRef q, res;
	uint64_t set_tags = 0, clear_tags = 0;
	if (!looked) { windows = (SpaceWindows)skylight_symbol("SLSCopyWindowsWithOptionsAndTags"); looked = 1; }
	if (!windows || !conn) { fprintf(stderr, "window-spaces: SkyLight lacks SLSCopyWindowsWithOptionsAndTags\n"); return NULL; }
	if (!space) return NULL;
	q = single_number_array(kCFNumberSInt64Type, &space);
	res = q ? windows(conn(), 0, q, 0x2, &set_tags, &clear_tags) : NULL;
	if (q) CFRelease(q);
	return res;
}
