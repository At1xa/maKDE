#include "../src/menubar/panel-image.hpp"
#include "../src/menubar/panel-image.h"

extern "C" CGImageRef
panel_raster_mask_side(const char *directory, unsigned south, double width,
                       double height, double scale, unsigned borders)
{
    std::string error;
    return menuPanel::mask(directory, south ? "bottom" : "top", borders,
                           width, height, scale, error);
}

extern "C" CGImageRef
panel_raster_stretch_side(const char *directory, unsigned south, double width,
                          double height, double scale, unsigned borders)
{
    std::string error;
    return menuPanel::stretchMask(directory, south ? "bottom" : "top", borders,
                                  width, height, scale, error);
}

extern "C" CGImageRef
panel_raster_render(const char *directory, unsigned mask, double width,
                    double height, double scale, unsigned borders)
{
    std::string error;
#ifdef MAK4_COMPACT_MASKS
    if (mask) return menuPanel::stretchMask(directory, "top", borders, width, height, scale, error);
#endif
    return mask ? menuPanel::mask(directory, "top", borders, width, height, scale, error)
                : menuPanel::image(directory, "top", borders, width, height, scale, error);
}

extern "C" void
panel_raster_usage(size_t out[5])
{
    for (unsigned i = 0; i < 5; ++i) out[i] = 0;
    mak4_panel_cache_usage(&out[0], &out[1]);
}

extern "C" void panel_raster_clear(void) { menuPanel::clear(); }
