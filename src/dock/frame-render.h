#ifndef MAK4_DOCK_FRAME_RENDER_H
#define MAK4_DOCK_FRAME_RENDER_H

#include <CoreGraphics/CoreGraphics.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

struct mak4_frame_assets;

struct mak4_frame_assets *mak4_frame_assets_open(const char *dir, char *err,
    size_t err_cap);
void mak4_frame_assets_close(struct mak4_frame_assets *assets);
CGImageRef mak4_frame_assets_render(const struct mak4_frame_assets *assets,
    const char *side, double w, double h, double scale, double *x_pad,
    double *y_pad, char *err, size_t err_cap);

#ifdef __cplusplus
}
#endif
#endif
