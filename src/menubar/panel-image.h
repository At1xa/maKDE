#ifndef MAK4_PANEL_IMAGE_H
#define MAK4_PANEL_IMAGE_H

#include <stddef.h>

/* The Oxygen panel artwork cache (panel-image.cpp) for C callers.
 * Requires CoreGraphics. */
#ifdef __cplusplus
extern "C" {
#endif

/* KSvg fixed margins of the location's frame (left, top, right, bottom);
 * zero when the assets cannot be read. */
__attribute__((visibility("hidden"))) int mak4_panel_margins(
    const char *directory, const char *location, double out[4]);
/* UI boundary: failures throw the same C++ exception as existing callers. */
__attribute__((visibility("hidden"))) void mak4_panel_require(
    int condition, const char *reason);
__attribute__((visibility("hidden"))) void mak4_panel_checked_margins(
    const char *directory, const char *location, double out[4]);
/* Caller-owned image; error receives a NUL-terminated diagnostic. */
__attribute__((visibility("hidden"))) CGImageRef mak4_panel_image(
    const char *directory, const char *location, unsigned borders,
    double width, double height, double scale, char *error, size_t size);
/* Releases cached images and decoded assets. */
__attribute__((visibility("hidden"))) void mak4_panel_cache_clear(void);
/* Cache-owned raster bytes and entries. */
__attribute__((visibility("hidden"))) void mak4_panel_cache_usage(
    size_t *bytes, size_t *entries);

#ifdef __cplusplus
}
#endif
#endif
