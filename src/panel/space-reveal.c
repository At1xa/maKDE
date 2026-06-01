/* SkyLight 995bcbdd56563d16bfa10ab357c2a13e:
 * SLSGetSpaceMenuBarReveal at 0x185d58ec8 returns the float reply as double.
 * Handler 0x185fcf204 reads min(menu Space+0x80, session limit).
 * The getter does not require a native output window.
 */
#include <dlfcn.h>
#include <mach-o/loader.h>
#include <stdint.h>
#include <string.h>

#include "../menubar/skylight-build.h"
#include "space-reveal.h"

double
mak4_space_reveal_read(uint64_t space)
{
	static double (*getter)(uint64_t);
	static int resolved;
	void *symbol;
	double value;

	if (!space)
		return -1;
	if (!resolved) {
		resolved = 1;
		symbol = dlsym(RTLD_DEFAULT, "SLSGetSpaceMenuBarReveal");
		if (mak4_skylight_build(symbol))
			getter = symbol;
	}
	if (!getter)
		return -1;
	value = getter(space);
	return value >= 0 && value <= 1 ? value : -1;
}
