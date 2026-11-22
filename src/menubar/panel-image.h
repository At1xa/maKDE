#ifndef MAK4_PANEL_IMAGE_H
#define MAK4_PANEL_IMAGE_H

#include <stddef.h>

/* The panel artwork cache (panel-image.c) for C callers.
 * Requires CoreGraphics. */
#ifdef __cplusplus
extern "C" {
#endif

struct mak4_panel_shadow_assets {
	CGImageRef tiles[8];
	double sizes[8][2];
	int hints[4];
};

/* KSvg fixed margins of the location's frame (left, top, right, bottom);
 * zero when the assets cannot be read. */
__attribute__((visibility("hidden"))) int mak4_panel_margins(
    const char *directory, const char *location, double out[4]);
__attribute__((visibility("hidden"))) int mak4_panel_margins_err(
    const char *directory, const char *location, double out[4],
    char *error, size_t size);
/* Caller-owned image; error receives a NUL-terminated diagnostic. */
__attribute__((visibility("hidden"))) CGImageRef mak4_panel_image(
    const char *directory, const char *location, unsigned borders,
    double width, double height, double scale, char *error, size_t size);
__attribute__((visibility("hidden"))) CGImageRef mak4_panel_mask(
    const char *directory, const char *location, unsigned borders,
    double width, double height, double scale, char *error, size_t size);
__attribute__((visibility("hidden"))) CGImageRef mak4_panel_stretch_mask(
    const char *directory, const char *location, unsigned borders,
    double width, double height, double scale, char *error, size_t size);
__attribute__((visibility("hidden"))) int mak4_panel_shadow(
    const char *directory, struct mak4_panel_shadow_assets *out,
    char *error, size_t size);
__attribute__((visibility("hidden"))) void mak4_panel_shadow_release(
    struct mak4_panel_shadow_assets *out);
/* Releases cached images and decoded assets. */
__attribute__((visibility("hidden"))) void mak4_panel_cache_clear(void);
/* Cache-owned raster bytes and entries. */
__attribute__((visibility("hidden"))) void mak4_panel_cache_usage(
    size_t *bytes, size_t *entries);

#ifdef __cplusplus
}
#endif
#endif
