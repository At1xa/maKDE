#include <CoreGraphics/CoreGraphics.h>
#include <dlfcn.h>
#include <limits.h>
#include <mach-o/loader.h>
#include <math.h>
#include <pthread.h>
#include <stdint.h>
#include <string.h>

#include "native-geometry.h"
#include "../menubar/skylight-build.h"

static void (*read_geometry)(uint32_t, CGRect *, int32_t *, int32_t *);
static uint32_t (*connection)(void);
static pthread_once_t once = PTHREAD_ONCE_INIT;

static void
resolve(void)
{
	void *read = dlsym(RTLD_DEFAULT, "SLSGetDockRectWithOrientation");
	void *main = dlsym(RTLD_DEFAULT, "SLSMainConnectionID");

	if (mak4_skylight_build(read) && mak4_skylight_build(main)) {
		read_geometry = read;
		connection = main;
	}
}

int
mak4_dock_geometry_read(struct mak4_dock_geometry *geometry)
{
	struct mak4_dock_geometry result = {
	    CGRectNull, INT32_MIN, INT32_MIN};
	uint32_t cid;

	pthread_once(&once, resolve);
	if (!read_geometry || !connection)
		return 0;
	/* Establish this client's native connection before reading geometry. */
	(void)CGMainDisplayID();
	cid = connection();
	if (!cid)
		return 0;
	/* REA 0x185d56548: void(cid, CGRect *, reason *, orientation *). */
	read_geometry(cid, &result.frame, &result.reason,
	    &result.orientation);
	if (CGRectIsNull(result.frame) ||
	    !isfinite(result.frame.origin.x) ||
	    !isfinite(result.frame.origin.y) ||
	    !isfinite(result.frame.size.width) ||
	    !isfinite(result.frame.size.height) ||
	    result.frame.size.width < 0 ||
	    result.frame.size.height < 0 || result.reason == INT32_MIN ||
	    result.orientation == INT32_MIN)
		return 0;
	*geometry = result;
	return 1;
}
