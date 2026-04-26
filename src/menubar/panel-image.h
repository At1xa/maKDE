#ifndef MAK4_PANEL_IMAGE_H
#define MAK4_PANEL_IMAGE_H

#include <stddef.h>

/* The Oxygen panel artwork cache (panel-image.cpp) for C callers. */
#ifdef __cplusplus
extern "C" {
#endif

/* KSvg fixed margins of the location's frame (left, top, right, bottom);
 * zero when the assets cannot be read. */
__attribute__((visibility("hidden"))) int mak4_panel_margins(
    const char *directory, const char *location, double out[4]);
/* Releases cached images and decoded assets. */
__attribute__((visibility("hidden"))) void mak4_panel_cache_clear(void);
/* Cache-owned raster bytes and entries. */
__attribute__((visibility("hidden"))) void mak4_panel_cache_usage(
    size_t *bytes, size_t *entries);

#ifdef __cplusplus
}
#endif
#endif
