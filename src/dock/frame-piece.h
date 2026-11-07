#ifndef MAK4_FRAME_PIECE_H
#define MAK4_FRAME_PIECE_H

/* Requires CoreGraphics. One: uniform sRGB colour; zero: varied pixels;
 * minus one: preparation failed. The image is borrowed. */
#ifdef __cplusplus
extern "C" {
#endif
int mak4_frame_piece(CGImageRef image, double rgba[4]);
#ifdef __cplusplus
}
#endif

#endif
