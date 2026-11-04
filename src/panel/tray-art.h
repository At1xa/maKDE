#ifndef MAK4_TRAY_ART_H
#define MAK4_TRAY_ART_H

/* Requires CoreGraphics/CoreGraphics.h. */

#ifdef __cplusplus
extern "C" {
#endif
/* Artwork root holding NAME/22.png and NAME/44.png; drops cached images. */
void tray_art_root(const char *dir);
/* The named Oxygen tray icon, cached; NULL when missing. Not retained. */
CGImageRef tray_art(const char *name, int retina, int active);
void tray_art_draw_cell(CGContextRef context, double width, double height,
    double scale, CGImageRef icon, const char *label, CGColorRef color);
/*
 * An applet cell of width by height points at scale: the 22 pt icon and an
 * optional label before it, centred together. Returns a new image.
 */
CGImageRef tray_art_create_cell(double width, double height, double scale,
    CGImageRef icon, const char *label, CGColorRef color) CF_RETURNS_RETAINED;
#ifdef __cplusplus
}
#endif
#endif
