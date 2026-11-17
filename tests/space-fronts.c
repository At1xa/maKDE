#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <sys/types.h>

#include <dlfcn.h>
#include <mach-o/loader.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/objc.h"
#include "../src/menubar/skylight-build.h"
#include "../src/menubar/spaces.h"
#include "../src/panel/space-state.h"

#define CHECK(e) do { \
        if (!(e)) { \
                fprintf(stderr, "%s:%d: failed %s\n", \
                    __FILE__, __LINE__, #e); \
                exit(1); \
        } \
} while (0)

static CFMutableArrayRef fixture;
static unsigned appreads[4], spacereads, snapshots;

static id
fixture_app(pid_t pid)
{
	CHECK(pid >= 1 && pid <= 3);
	appreads[pid]++;
	return (id)(uintptr_t)pid;
}

static long
fixture_policy(id app)
{
	return (uintptr_t)app == 1 ? 1 : 0;
}

static size_t
fixture_targets(id topology, struct mak4_space_target *out, size_t capacity)
{
	size_t i;

	(void)topology;
	for (i = 0; i < 2 && i < capacity; i++)
		out[i] = (struct mak4_space_target){0, CGRectZero, 1,
		    (i + 1) * 10, i == 1 ? 21 : 10, i == 1};
	return 2;
}

static CFArrayRef
fixture_windows(CGWindowListOption options, CGWindowID relative)
{
	CHECK(options == (kCGWindowListOptionAll |
	    kCGWindowListExcludeDesktopElements));
	CHECK(!relative);
	snapshots++;
	return CFRetain(fixture);
}

static uint32_t
connection(void)
{
	return 7;
}

static CFArrayRef
spaces(uint32_t cid, uint32_t selector, CFArrayRef ids)
{
	int wid;
	int64_t space;
	CFNumberRef n;
	CFArrayRef result;

	CHECK(cid == 7 && selector == 7 && CFArrayGetCount(ids) == 1);
	CHECK(CFNumberGetValue(CFArrayGetValueAtIndex(ids, 0),
	    kCFNumberIntType, &wid));
	spacereads++;
	space = wid == 2 ? 10 : 20;
	n = CFNumberCreate(NULL, kCFNumberSInt64Type, &space);
	result = CFArrayCreate(NULL, (const void **)&n, 1,
	    &kCFTypeArrayCallBacks);
	CFRelease(n);
	return result;
}

static void *
fixture_symbol(void *handle, const char *name)
{
	CHECK(handle == RTLD_DEFAULT);
	if (!strcmp(name, "SLSCopySpacesForWindows"))
		return spaces;
	CHECK(!strcmp(name, "SLSMainConnectionID"));
	return connection;
}

static int
fixture_admitted(const void *symbol)
{
	return symbol != NULL;
}

#undef MSG
#undef MSG1
#define MSG(R, o, s) ((R)fixture_policy(o))
#define MSG1(R, o, s, T, a) ((R)fixture_app(a))
#define mak4_space_targets fixture_targets
#define CGWindowListCopyWindowInfo fixture_windows
#define dlsym fixture_symbol
#define mak4_skylight_build fixture_admitted
#include "../src/panel/space-fronts.c"
#undef mak4_skylight_build
#undef dlsym
#undef CGWindowListCopyWindowInfo
#undef mak4_space_targets

double
mak4_space_reveal_read(uint64_t space)
{
	(void)space;
	abort();
}

static void
window(int wid, int pid, int layer, int alpha)
{
	const void *keys[] = {kCGWindowNumber, kCGWindowOwnerPID,
	    kCGWindowLayer, kCGWindowAlpha};
	int values[] = {wid, pid, layer, alpha};
	CFMutableDictionaryRef info;
	CFNumberRef n;
	size_t i;

	info = CFDictionaryCreateMutable(NULL, 0,
	    &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	for (i = 0; i < 4; i++) {
		n = CFNumberCreate(NULL, kCFNumberIntType, &values[i]);
		CFDictionarySetValue(info, keys[i], n);
		CFRelease(n);
	}
	CFArrayAppendValue(fixture, info);
	CFRelease(info);
}

int
main(void)
{
	struct mak4_space_state state = {0};

	fixture = CFArrayCreateMutable(NULL, 0, &kCFTypeArrayCallBacks);
	window(1, 3, 25, 1);
	window(1, 3, 0, 0);
	window(1, 1, 0, 1);
	window(2, 2, 0, 1);
	window(3, 2, 0, 1);
	window(4, 3, 0, 1);
	mak4_space_seed_fronts(&state, (id)fixture);
	CHECK(mak4_space_front(&state, "1:10") == 2);
	CHECK(mak4_space_front(&state, "1:21") == 2);
	CHECK(appreads[1] == 1 && appreads[2] == 1 && !appreads[3]);
	CHECK(spacereads == 2 && snapshots == 1);
	mak4_space_seed_fronts(&state, (id)fixture);
	CHECK(spacereads == 2 && snapshots == 1);
	mak4_space_clear(&state);
	memset(appreads, 0, sizeof(appreads));
	spacereads = 0;
	mak4_space_set_front(&state, "1:10", 3);
	mak4_space_seed_fronts(&state, (id)fixture);
	CHECK(mak4_space_front(&state, "1:10") == 3);
	CHECK(mak4_space_front(&state, "1:21") == 2);
	CHECK(appreads[2] == 1 && !appreads[3]);
	mak4_space_clear(&state);
	CFRelease(fixture);
	puts("PASS: ordinary owners, policy caching, early completion "
	    "known fronts and fullscreen parent membership");
	return 0;
}
