#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dlfcn.h>
#include <limits.h>
#include <mach-o/loader.h>
#include <pthread.h>
#include <stdint.h>
#include <string.h>

#include "native-spaces.h"
#include "../menubar/skylight-build.h"

static int
integer(CFDictionaryRef space, CFStringRef key, int64_t *value)
{
	CFNumberRef n = CFDictionaryGetValue(space, key);
	return n && CFGetTypeID(n) == CFNumberGetTypeID() && CFNumberGetValue(n, kCFNumberSInt64Type, value);
}

int
mak4_dock_workspace_count(CFArrayRef displays, int32_t *count)
{
	CFMutableSetRef identities;
	int valid = 0;

	*count = 0;
	if (!displays || CFGetTypeID(displays) != CFArrayGetTypeID() || !CFArrayGetCount(displays) ||
	    !(identities = CFSetCreateMutable(NULL, 0, &kCFTypeSetCallBacks)))
		return 0;
	for (CFIndex i = 0; i < CFArrayGetCount(displays); i++) {
		CFDictionaryRef display = CFArrayGetValueAtIndex(displays, i);
		CFArrayRef spaces;
		if (!display || CFGetTypeID(display) != CFDictionaryGetTypeID() ||
		    !(spaces = CFDictionaryGetValue(display, CFSTR("Spaces"))) ||
		    CFGetTypeID(spaces) != CFArrayGetTypeID() || !CFArrayGetCount(spaces))
			goto done;
		for (CFIndex j = 0; j < CFArrayGetCount(spaces); j++) {
			CFDictionaryRef space = CFArrayGetValueAtIndex(spaces, j);
			int64_t kind, number;
			CFNumberRef identifier;
			if (!space || CFGetTypeID(space) != CFDictionaryGetTypeID() ||
			    !integer(space, CFSTR("type"), &kind) || kind < 0 ||
			    !integer(space, CFSTR("id64"), &number) || number <= 0)
				goto done;
			if (kind) continue;
			identifier = CFDictionaryGetValue(space, CFSTR("id64"));
			if (CFSetContainsValue(identities, identifier)) goto done;
			CFSetAddValue(identities, identifier);
			if (CFSetGetCount(identities) > INT32_MAX) goto done;
		}
	}
	if (CFSetGetCount(identities)) { *count = (int32_t)CFSetGetCount(identities); valid = 1; }
done:
	CFRelease(identities);
	return valid;
}

static CFArrayRef (*copy_spaces)(uint32_t);
static uint32_t (*connection)(void);
static pthread_once_t once = PTHREAD_ONCE_INIT;

static void
resolve(void)
{
	void *copy = dlsym(RTLD_DEFAULT, "SLSCopyManagedDisplaySpaces"), *main = dlsym(RTLD_DEFAULT, "SLSMainConnectionID");
	if (mak4_skylight_build(copy) && mak4_skylight_build(main)) { copy_spaces = copy; connection = main; }
}

int
mak4_dock_workspace_read(int32_t *count)
{
	CFArrayRef displays;
	uint32_t cid;
	int valid;
	*count = 0;
	pthread_once(&once, resolve);
	if (!copy_spaces || !connection || ((void)CGMainDisplayID(), !(cid = connection()))) return 0;
	displays = copy_spaces(cid);
	valid = mak4_dock_workspace_count(displays, count);
	if (displays) CFRelease(displays);
	return valid;
}
