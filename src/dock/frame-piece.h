#ifndef MKD_FRAME_PIECE_H
#define MKD_FRAME_PIECE_H

/* Requires CoreGraphics. One: uniform sRGB colour; zero: varied pixels;
 * minus one: preparation failed. The image is borrowed. */
int mkd_frame_piece(CGImageRef image, double rgba[4]);

#endif
