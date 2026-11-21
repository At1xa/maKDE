#include <CoreFoundation/CoreFoundation.h>
#include <dlfcn.h>
#include <mach-o/loader.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../menubar/skylight-build.h"
#include "window-spaces.h"

typedef CFArrayRef (*Spaces)(uint32_t, uint32_t, CFArrayRef);
typedef uint32_t (*Connection)(void);

CFArrayRef
mak4_window_spaces(uint32_t window)
{
	static Spaces spaces;
	static Connection connection;
	static int looked;
	CFNumberRef number;
	CFArrayRef query, result;
	void *s, *c;

	if (!looked) {
		s = dlsym(RTLD_DEFAULT, "SLSCopySpacesForWindows");
		c = dlsym(RTLD_DEFAULT, "SLSMainConnectionID");
		if (mak4_skylight_build(s) && mak4_skylight_build(c)) {
			spaces = (Spaces)s;
			connection = (Connection)c;
		}
		looked = 1;
	}
	if (!spaces || !connection) {
		fprintf(stderr, "window-spaces: SkyLight lacks "
		    "SLSCopySpacesForWindows\n");
		return NULL;
	}
	number = CFNumberCreate(NULL, kCFNumberSInt32Type, &window);
	query = number ? CFArrayCreate(NULL, (const void **)&number, 1,
	    &kCFTypeArrayCallBacks) : NULL;
	if (number)
		CFRelease(number);
	result = query ? spaces(connection(), 7, query) : NULL;
	if (query)
		CFRelease(query);
	if (!result)
		fprintf(stderr, "window-spaces: no Spaces for window %u\n",
		    window);
	return result;
}
