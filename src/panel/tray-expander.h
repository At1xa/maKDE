#ifndef MAK4_TRAY_EXPANDER_H
#define MAK4_TRAY_EXPANDER_H

#ifdef __cplusplus
extern "C" {
#endif
/*
 * The system tray's expander arrows (ExpanderArrow.qml) in layer, a CALayer
 * of width by height points: collapsed or expanded, animating a change.
 */
void tray_expander_show(void *layer, double width, double height,
    double scale, int expanded, int hovered);
/* Removes the arrows from layer. */
void tray_expander_clear(void *layer);
#ifdef __cplusplus
}
#endif
#endif
