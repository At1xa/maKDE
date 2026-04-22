/* Requires CoreGraphics and raster-cache.h. Shared client renderer bridge. */
#ifndef MAK4_RASTER_POLICY_H
#define MAK4_RASTER_POLICY_H

#ifdef __cplusplus
extern "C" {
#endif

void mak4_panel_raster_use(struct mak4_raster_transition *transition,
    CGImageRef image, int gap, int full_gap);
void mak4_panel_raster_settle(const struct mak4_raster_transition *transition);

#ifdef __cplusplus
}
#endif
#endif
