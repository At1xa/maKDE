#ifndef MAK4_DOCK_FRAME_H
#define MAK4_DOCK_FRAME_H

#include <CoreGraphics/CoreGraphics.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

enum mak4_frame_border {
	MAK4_BORDER_TOP = 1,
	MAK4_BORDER_BOTTOM = 2,
	MAK4_BORDER_LEFT = 4,
	MAK4_BORDER_RIGHT = 8,
	MAK4_BORDER_ALL = 15
};

struct mak4_frame_margins {
	double left, top, right, bottom;
};

struct mak4_frame_piece {
	char *name;
	CGImageRef image;
	double w, h;
	double rgba[4];
	int solid;
	int tile;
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

CGContextRef mak4_frame_context(size_t w, size_t h);
void mak4_frame_draw_piece(CGContextRef ctx, const struct mak4_frame_piece *p,
    CGRect top, double height, double scale);

CGImageRef mak4_frame_assets_render_mask(const struct mak4_frame_assets *assets,
    const char *side, double w, double h, double scale, unsigned borders,
    char *err, size_t err_cap);
CGImageRef mak4_frame_assets_render_frame(const struct mak4_frame_assets *assets,
    const char *side, double w, double h, double scale, unsigned borders,
    char *err, size_t err_cap);
CGImageRef mak4_frame_assets_render_borders(
    const struct mak4_frame_assets *assets, const char *side, double w,
    double h, double scale, unsigned borders, char *err, size_t err_cap);
CGImageRef mak4_frame_assets_render(const struct mak4_frame_assets *assets,
    const char *side, double w, double h, double scale, double *x_pad,
    double *y_pad, char *err, size_t err_cap);

int mak4_frame_save_png(CGImageRef image, const char *path, char *err,
    size_t err_cap);

#ifdef __cplusplus
}
#endif
#endif
