#include "../../src/menubar/panel-image.hpp"

extern "C" CGImageRef
panel_raster_render(const char *directory, unsigned mask, double width,
                    double height, double scale, unsigned borders)
{
    std::string error;
    return mask ? menuPanel::mask(directory, "top", borders, width, height, scale, error)
                : menuPanel::image(directory, "top", borders, width, height, scale, error);
}

extern "C" void
panel_raster_usage(size_t out[5])
{
#ifdef MAK4_RASTER_STATS
    menuPanel::cacheUsage(out);
#else
    for (unsigned i = 0; i < 5; ++i) out[i] = 0;
#endif
}

extern "C" void panel_raster_clear(void) { menuPanel::clear(); }
