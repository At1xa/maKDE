#include <CoreFoundation/CoreFoundation.h>
#include <dlfcn.h>
#include <mach-o/loader.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../menubar/skylight-build.h"
#include "window-spaces.h"

typedef CFArrayRef (*Spaces)(uint32_t, uint32_t, CFArrayRef);
typedef CFArrayRef (*SpaceWindows)(uint32_t, uint32_t, CFArrayRef, uint32_t,
                                   uint64_t *, uint64_t *);
typedef uint32_t (*Connection)(void);

static void *
skylight_symbol(const char *name)
{
	void *sym = dlsym(RTLD_DEFAULT, name);

	return mak4_skylight_build(sym) ? sym : NULL;
}

static Connection
main_connection(void)
{
	static Connection connection;
	static int looked;

	if (!looked) {
		connection =
			(Connection)skylight_symbol("SLSMainConnectionID");
		looked = 1;
	}
	return connection;
}

static CFArrayRef
single_number_array(CFNumberType type, const void *value)
{
	CFNumberRef number = CFNumberCreate(NULL, type, value);
	CFArrayRef array = number ? CFArrayCreate(NULL, (const void **)&number,
	                                          1, &kCFTypeArrayCallBacks) :
	                            NULL;

	if (number)
		CFRelease(number);
	return array;
}

CFArrayRef
mak4_window_spaces(uint32_t window)
{
	static Spaces spaces;
	static int looked;
	Connection connection = main_connection();
	CFArrayRef query, result;

	if (!looked) {
		spaces = (Spaces)skylight_symbol("SLSCopySpacesForWindows");
		looked = 1;
	}
	if (!spaces || !connection) {
		fprintf(stderr, "window-spaces: SkyLight lacks "
		                "SLSCopySpacesForWindows\n");
		return NULL;
	}
	query = single_number_array(kCFNumberSInt32Type, &window);
	result = query ? spaces(connection(), 7, query) : NULL;
	if (query)
		CFRelease(query);
	if (!result)
		fprintf(stderr, "window-spaces: no Spaces for window %u\n",
		        window);
	return result;
}

CFArrayRef
mak4_space_window_ids(uint64_t space)
{
	static SpaceWindows windows;
	static int looked;
	Connection connection = main_connection();
	CFArrayRef query, result;
	uint64_t set_tags = 0, clear_tags = 0;

	if (!looked) {
		windows = (SpaceWindows)skylight_symbol(
			"SLSCopyWindowsWithOptionsAndTags");
		looked = 1;
	}
	if (!windows || !connection) {
		fprintf(stderr, "window-spaces: SkyLight lacks "
		                "SLSCopyWindowsWithOptionsAndTags\n");
		return NULL;
	}
	if (!space)
		return NULL;
	query = single_number_array(kCFNumberSInt64Type, &space);
	result = query ? windows(connection(), 0, query, 0x2, &set_tags,
	                         &clear_tags) :
	                 NULL;
	if (query)
		CFRelease(query);
	return result;
}
