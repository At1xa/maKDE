#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <sys/types.h>

#include <dlfcn.h>
#include <mach-o/loader.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "../objc.h"
#include "../menubar/skylight-build.h"
#include "../menubar/spaces.h"
#include "space-fronts.h"
#include "space-state.h"

typedef CFArrayRef (*Spaces)(uint32_t, uint32_t, CFArrayRef);
typedef uint32_t (*Connection)(void);

static double
number(CFDictionaryRef window, CFStringRef key)
{
	CFNumberRef value = CFDictionaryGetValue(window, key);
	double n = 0;

	if (value)
		CFNumberGetValue(value, kCFNumberDoubleType, &n);
	return n;
}

static int
regular(CFMutableDictionaryRef owners, pid_t pid)
{
	const void *key = (const void *)(uintptr_t)pid, *value;
	id app;
	int result;

	if ((value = CFDictionaryGetValue(owners, key)))
		return value == (const void *)1;
	app = MSG1(id, CLS("NSRunningApplication"),
	    "runningApplicationWithProcessIdentifier:", pid_t, pid);
	result = app && MSG(long, app, "activationPolicy") == 0;
	CFDictionarySetValue(owners, key,
	    (const void *)(uintptr_t)(result ? 1 : 2));
	return result;
}

void
mak4_space_seed_fronts(struct mak4_space_state *state, id topology)
{
	static Spaces spacesfor;
	static Connection connection;
	static int looked;
	struct mak4_space_target *targets;
	CFMutableDictionaryRef owners;
	CFArrayRef windows, ids, spaces;
	CFDictionaryRef window;
	CFTypeRef wid;
	char (*keys)[48];
	CFIndex i, j;
	size_t n, found, k, pending = 0;
	uint64_t space;
	uint32_t cid;
	pid_t pid;
	void *p;

	if (!looked) {
		p = dlsym(RTLD_DEFAULT, "SLSCopySpacesForWindows");
		spacesfor = mak4_skylight_build(p) ? (Spaces)p : NULL;
		p = dlsym(RTLD_DEFAULT, "SLSMainConnectionID");
		connection = mak4_skylight_build(p) ? (Connection)p : NULL;
		looked = 1;
	}
	if (!spacesfor || !connection)
		return;
	if (!topology)
		topology = mak4_native_managed_displays();
	if (!(n = mak4_space_targets(topology, NULL, 0)))
		return;
	targets = calloc(n, sizeof(*targets));
	keys = calloc(n, sizeof(*keys));
	if (!targets || !keys)
		goto done;
	found = mak4_space_targets(topology, targets, n);
	if (found < n)
		n = found;
	for (k = 0; k < n; k++) {
		mak4_space_key(&targets[k], keys[k]);
		if (!mak4_space_front(state, keys[k]))
			pending++;
	}
	if (!pending)
		goto done;
	owners = CFDictionaryCreateMutable(NULL, 0, NULL, NULL);
	windows = CGWindowListCopyWindowInfo(kCGWindowListOptionAll |
	    kCGWindowListExcludeDesktopElements, kCGNullWindowID);
	if (!windows || !owners)
		goto release;
	cid = connection();
	for (i = 0; pending && i < CFArrayGetCount(windows); i++) {
		window = CFArrayGetValueAtIndex(windows, i);
		if (number(window, kCGWindowLayer) != 0 ||
		    number(window, kCGWindowAlpha) <= 0)
			continue;
		pid = (pid_t)number(window, kCGWindowOwnerPID);
		if (pid <= 0 || !regular(owners, pid))
			continue;
		wid = CFDictionaryGetValue(window, kCGWindowNumber);
		if (!wid)
			continue;
		ids = CFArrayCreate(NULL, &wid, 1, &kCFTypeArrayCallBacks);
		if (!ids)
			continue;
		spaces = spacesfor(cid, 7, ids);
		CFRelease(ids);
		if (!spaces)
			continue;
		for (j = 0; j < CFArrayGetCount(spaces); j++) {
			space = 0;
			CFNumberGetValue(CFArrayGetValueAtIndex(spaces, j),
			    kCFNumberSInt64Type, &space);
			for (k = 0; k < n; k++) {
				if ((targets[k].space != space &&
				    targets[k].parent != space) ||
				    mak4_space_front(state, keys[k]))
					continue;
				mak4_space_set_front(state, keys[k], pid);
				pending--;
			}
		}
		CFRelease(spaces);
	}
release:
	if (windows)
		CFRelease(windows);
	if (owners)
		CFRelease(owners);
done:
	free(keys);
	free(targets);
}
