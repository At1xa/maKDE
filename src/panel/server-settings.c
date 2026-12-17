#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "../asset-path.h"
#include "../menubar/panel-geometry.h"
#include "../menubar/surface.h"
#include "../objc.h"
#include "server-settings.h"

static int
milli(double v)
{
	long n;

	if (!isfinite(v) || v <= 0.0)
		return 0;
	n = lround(v * 1000.0);
	if (n < 0)
		return 0;
	if (n > 10000)
		return 10000;
	return (int)n;
}

static int
settings_values(id cfg, const char *root, long rgb[3], long *bar, long *bot,
                long *sw, long *sh, unsigned long *did, int blur_out[5])
{
	char assets[1024];
	id resolved, docked;
	struct mkd_blur blur;
	double sat, con, inten, c[3];
	CGDirectDisplayID main_did;
	int loc;
	CGRect screen, frame;

	if (!mkd_kind(cfg, "NSDictionary") || mkd_surface_validate(cfg))
		return 1;
	resolved = MSG(id, MSG(id, cfg, "mutableCopy"), "autorelease");
	if (!resolved)
		return 1;
	if (!mkd_get(resolved, "panelAssets") &&
	    mkd_asset_dir(root, "panel", assets, sizeof(assets)))
		mkd_put(resolved, "panelAssets", STR(assets));
	*bar = 0;
	*bot = 0;
	*sw = 0;
	*sh = 0;
	*did = 1;
	loc = mkd_surface_config(resolved).location;
	if (loc == MKD_PANEL_LOCATION_TOP ||
	    loc == MKD_PANEL_LOCATION_BOTTOM) {
		main_did = CGMainDisplayID();
		screen = main_did ? CGDisplayBounds(main_did) : CGRectZero;
		if (!main_did || CGRectIsEmpty(screen))
			return 1;
		docked = MSG(id, MSG(id, resolved, "mutableCopy"),
		             "autorelease");
		if (!docked)
			return 1;
		mkd_put(docked, "floating", mkd_boolean(0));
		screen.origin = CGPointZero;
		*sw = lround(screen.size.width);
		*sh = lround(screen.size.height);
		*did = (unsigned long)main_did;
		frame = mkd_surface_for(docked, screen, 0, 0).frame;
		if (loc == MKD_PANEL_LOCATION_TOP)
			*bar = lround(CGRectGetMaxY(screen) -
			              CGRectGetMinY(frame));
		else
			*bot = lround(CGRectGetMaxY(frame) -
			              CGRectGetMinY(screen));
	}
	if (mkd_surface_rgb(mkd_get(resolved, "background"), c)) {
		rgb[0] = lround(c[0] * 255.0);
		rgb[1] = lround(c[1] * 255.0);
		rgb[2] = lround(c[2] * 255.0);
	} else {
		rgb[0] = 41;
		rgb[1] = 46;
		rgb[2] = 51;
	}
	blur = mkd_surface_blur(resolved);
	sat = blur.contrast.enabled ? blur.contrast.saturation : 1.0;
	con = blur.contrast.enabled ? blur.contrast.contrast : 1.0;
	inten = blur.contrast.enabled ? blur.contrast.intensity : 1.0;
	blur_out[0] = blur.strength;
	blur_out[1] = milli(sat);
	blur_out[2] = blur.noise;
	blur_out[3] = milli(con);
	blur_out[4] = milli(inten);
	return 0;
}

int
mkd_panel_write_server_settings(void *cfg, const char *root, const char *path)
{
	long rgb[3], bar, bot, sw, sh;
	unsigned long did;
	int blur[5], res;
	void *pool;
	FILE *f;

	if (!cfg || !root || !path || !*path)
		return 1;
	pool = objc_autoreleasePoolPush();
	res = settings_values((id)cfg, root, rgb, &bar, &bot, &sw, &sh, &did,
	                      blur);
	objc_autoreleasePoolPop(pool);
	if (res)
		return res;
	if (!(f = fopen(path, "w")))
		return 1;
	fprintf(f, "outputs-retire %ld %ld %ld %ld %ld %ld %ld %lu\n", rgb[0],
	        rgb[1], rgb[2], bar, bot, sw, sh, did);
	if (blur[0] <= 0)
		fputs("kawase-off\n", f);
	else
		fprintf(f, "kawase-on %d %d %d %d %d\n", blur[0], blur[1],
		        blur[2], blur[3], blur[4]);
	fprintf(f, "overview-tiling %ld %ld\n", bar, bot);
	res = ferror(f) != 0;
	if (fclose(f) != 0)
		res = 1;
	if (res)
		unlink(path);
	return res;
}

int
mkd_panel_server_settings(const char *cmd, const char *root)
{
	long rgb[3], bar, bot, sw, sh;
	unsigned long did;
	int settings, blur[5], res;
	void *pool;

	settings = !strcmp(cmd, "server-settings");
	if (!settings && strcmp(cmd, "background") && strcmp(cmd, "bar") &&
	    strcmp(cmd, "blur") && strcmp(cmd, "tiling") &&
	    strcmp(cmd, "screen"))
		return -1;
	pool = objc_autoreleasePoolPush();
	res = settings_values(mkd_surface_configuration(STR(root), 0), root,
	                      rgb, &bar, &bot, &sw, &sh, &did, blur);
	objc_autoreleasePoolPop(pool);
	if (res)
		return res;
	if (settings)
		printf("outputs-retire %ld %ld %ld %ld %ld %ld %ld %lu\n",
		       rgb[0], rgb[1], rgb[2], bar, bot, sw, sh, did);
	else if (!strcmp(cmd, "background"))
		printf("%ld %ld %ld\n", rgb[0], rgb[1], rgb[2]);
	else if (!strcmp(cmd, "bar"))
		printf("%ld\n", bar);
	else if (!strcmp(cmd, "tiling"))
		printf("%ld %ld\n", bar, bot);
	else if (!strcmp(cmd, "screen"))
		printf("%ld %ld %lu\n", sw, sh, did);
	if (settings) {
		if (blur[0] <= 0)
			puts("kawase-off");
		else
			printf("kawase-on %d %d %d %d %d\n", blur[0], blur[1],
			       blur[2], blur[3], blur[4]);
		printf("overview-tiling %ld %ld\n", bar, bot);
	} else if (!strcmp(cmd, "blur")) {
		printf("%d %d %d %d %d\n", blur[0], blur[1], blur[2], blur[3],
		       blur[4]);
	}
	return ferror(stdout) ? 1 : 0;
}
