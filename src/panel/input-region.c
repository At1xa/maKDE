/* SkyLight 995bcbdd-5656-3d16-bfa1-0ab357c2a13e:
 * SLSSetWindowEventShape serializes a local, top-left region at 0x185cbb8e4;
 * WSWindowSetEventShape retains it separately from the rendered shape.
 */
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dlfcn.h>
#include <stdint.h>

#include "input-region.h"

int
mak4_panel_input_region(uint32_t window, CGRect body)
{
	int (*connection)(void);
	int (*create)(const CGRect *, CFTypeRef *);
	void (*set)(int, uint32_t, CFTypeRef);
	CFTypeRef region = NULL;
	int result;

	connection = dlsym(RTLD_DEFAULT, "SLSMainConnectionID");
	create = dlsym(RTLD_DEFAULT, "CGSNewRegionWithRect");
	set = dlsym(RTLD_DEFAULT, "SLSSetWindowEventShape");
	if (!connection || !create || !set || !window)
		return -1;
	result = create(&body, &region);
	if (result || !region)
		return -1;
	set(connection(), window, region);
	CFRelease(region);
	return 0;
}
