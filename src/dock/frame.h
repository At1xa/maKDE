#ifndef MAK4_DOCK_FRAME_H
#define MAK4_DOCK_FRAME_H

#include <CoreGraphics/CoreGraphics.h>
#include <stddef.h>

enum mak4_frame_border {
	MAK4_BORDER_TOP = 1,
	MAK4_BORDER_BOTTOM = 2,
	MAK4_BORDER_LEFT = 4,
	MAK4_BORDER_RIGHT = 8,
	MAK4_BORDER_ALL = 15
};
enum mak4_frame_part {
	MAK4_FRAME_CENTER = 0,
	MAK4_FRAME_TOP,
	MAK4_FRAME_BOTTOM,
	MAK4_FRAME_LEFT,
	MAK4_FRAME_RIGHT,
	MAK4_FRAME_TOPLEFT,
	MAK4_FRAME_TOPRIGHT,
	MAK4_FRAME_BOTTOMLEFT,
	MAK4_FRAME_BOTTOMRIGHT,
	MAK4_FRAME_PARTS
};
struct mak4_frame_margins {
	double left, top, right, bottom;
};
struct mak4_frame_piece {
	char *name;
	CGImageRef image;
	double w, h, rgba[4];
	int solid, tile;
};
struct mak4_frame_piece_rect {
	const struct mak4_frame_piece *piece;
	double x, y, w, h;
};
struct mak4_frame_assets;

struct mak4_frame_assets *mak4_frame_assets_open(const char *dir, char *err,
    size_t err_cap);
struct mak4_frame_assets *mak4_frame_assets_open_side(const char *dir,
    const char *only, char *err, size_t err_cap);
void mak4_frame_assets_close(struct mak4_frame_assets *assets);
const struct mak4_frame_piece *mak4_frame_assets_find(
    const struct mak4_frame_assets *assets, const char *name);
int mak4_frame_assets_margins(const struct mak4_frame_assets *assets,
    const char *prefix, struct mak4_frame_margins *out);
int mak4_frame_assets_insets(const struct mak4_frame_assets *assets,
    const char *prefix, struct mak4_frame_margins *out);
int mak4_frame_assets_composed(const struct mak4_frame_assets *assets,
    const char *side);
/* Top-down 9-slice piece geometry (origin top-left). When composed is 1,
 * center spans the full frame and mask_out gets the mask-* 9-slice layout. */
int mak4_frame_assets_layout(const struct mak4_frame_assets *assets,
    const char *side, double w, double h, unsigned borders,
    struct mak4_frame_piece_rect out[MAK4_FRAME_PARTS], int *composed_out,
    struct mak4_frame_piece_rect mask_out[MAK4_FRAME_PARTS], char *err,
    size_t err_cap);
CGContextRef mak4_frame_context(size_t w, size_t h);
void mak4_frame_draw_piece(CGContextRef ctx, const struct mak4_frame_piece *p,
    CGRect top, double height, double scale);
CGImageRef mak4_frame_assets_render_mask(
    const struct mak4_frame_assets *assets, const char *side, double w,
    double h, double scale, unsigned borders, char *err, size_t err_cap);
CGImageRef mak4_frame_assets_render_frame(
    const struct mak4_frame_assets *assets, const char *side, double w,
    double h, double scale, unsigned borders, char *err, size_t err_cap);
CGImageRef mak4_frame_assets_render_borders(
    const struct mak4_frame_assets *assets, const char *side, double w,
    double h, double scale, unsigned borders, char *err, size_t err_cap);
CGImageRef mak4_frame_assets_render(const struct mak4_frame_assets *assets,
    const char *side, double w, double h, double scale, double *x_pad,
    double *y_pad, char *err, size_t err_cap);
int mak4_frame_save_png(CGImageRef image, const char *path, char *err,
    size_t err_cap);
#endif
