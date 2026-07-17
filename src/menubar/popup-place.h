#ifndef MAK4_POPUP_PLACE_H
#define MAK4_POPUP_PLACE_H

/* Requires CoreGraphics/CGGeometry.h. Cocoa screen coordinates (y up). */

/* A window's transparent band around its content (shadows, menu padding). */
struct PopupMargin {
	double top, left, bottom, right;
};

/* Top of a popup window that puts its content's panel-side edge on edge. */
static inline double
popup_edge_top(double edge, int toppanel, double height, double margin)
{
	return toppanel ? edge + margin : edge + height - margin;
}

#ifdef __cplusplus
extern "C" {
#endif
/* Top-left of an applet popup window placed from slot (see popup-place.c). */
CGPoint popup_place(CGRect slot, double edge, CGRect screen, CGSize size,
    struct PopupMargin margin, double spacing);
#ifdef __cplusplus
}
#endif
#endif
