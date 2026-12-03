#ifndef MAK4_PANEL_IMAGE_H
#define MAK4_PANEL_IMAGE_H

#include <stddef.h>

/* The panel artwork cache (panel-image.c) for C callers.
 * Requires CoreGraphics. */

struct mak4_panel_assets;
struct mak4_frame_assets;

struct mak4_panel_shadow_assets {
	CGImageRef tiles[8];
	double sizes[8][2];
	int hints[4];
};

/* Retained panel frame artwork bundle shared across Spaces and monitors. */
__attribute__((visibility("hidden"))) struct mak4_panel_assets *
mak4_panel_assets_retain(const char *directory, const char *location,
                         char *error, size_t size);
__attribute__((visibility("hidden"))) const struct mak4_frame_assets *
mak4_panel_assets_frame(const struct mak4_panel_assets *assets);
__attribute__((visibility("hidden"))) const char *
mak4_panel_assets_side(const struct mak4_panel_assets *assets);
__attribute__((visibility("hidden"))) void
mak4_panel_assets_release(struct mak4_panel_assets *assets);

/* KSvg fixed margins of the location's frame (left, top, right, bottom);
 * zero when the assets cannot be read. */
__attribute__((visibility("hidden"))) int
mak4_panel_margins(const char *directory, const char *location, double out[4]);
__attribute__((visibility("hidden"))) int
mak4_panel_margins_err(const char *directory, const char *location,
                       double out[4], char *error, size_t size);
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
__attribute__((visibility("hidden"))) int
mak4_panel_shadow(const char *directory, struct mak4_panel_shadow_assets *out,
                  char *error, size_t size);
__attribute__((visibility("hidden"))) void
mak4_panel_shadow_release(struct mak4_panel_shadow_assets *out);
/* Releases cached images and decoded assets. */
__attribute__((visibility("hidden"))) void mak4_panel_cache_clear(void);
/* Cache-owned raster bytes and entries. */
__attribute__((visibility("hidden"))) void
mak4_panel_cache_usage(size_t *bytes, size_t *entries);

#endif
