#include <CoreGraphics/CoreGraphics.h>
#include <stddef.h>

#include "../src/menubar/panel-image.h"

CGImageRef
panel_raster_mask_side(const char *directory, unsigned south, double width,
                       double height, double scale, unsigned borders)
{
	char err[512] = "";

	return mak4_panel_mask(directory, south ? "bottom" : "top", borders,
	                       width, height, scale, err, sizeof(err));
}

CGImageRef
panel_raster_stretch_side(const char *directory, unsigned south, double width,
                          double height, double scale, unsigned borders)
{
	char err[512] = "";

	return mak4_panel_stretch_mask(directory, south ? "bottom" : "top",
	                               borders, width, height, scale, err,
	                               sizeof(err));
}

CGImageRef
panel_raster_render(const char *directory, unsigned mask, double width,
                    double height, double scale, unsigned borders)
{
	char err[512] = "";

#ifdef MAK4_COMPACT_MASKS
	if (mask)
		return mak4_panel_stretch_mask(directory, "top", borders,
		                               width, height, scale, err,
		                               sizeof(err));
#endif
	return mask ? mak4_panel_mask(directory, "top", borders, width, height,
	                              scale, err, sizeof(err)) :
	              mak4_panel_image(directory, "top", borders, width,
	                               height, scale, err, sizeof(err));
}

void
panel_raster_usage(size_t out[5])
{
	unsigned i;

	for (i = 0; i < 5; i++)
		out[i] = 0;
	mak4_panel_cache_usage(&out[0], &out[1]);
}

void
panel_raster_clear(void)
{
	mak4_panel_cache_clear();
}
