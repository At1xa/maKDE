#ifndef MAK4_POPUP_MATERIAL_H
#define MAK4_POPUP_MATERIAL_H

#ifdef __cplusplus
extern "C" {
#endif
/*
 * Give this process's popups the panel's look over KWin's blur: the solid
 * fill of each popup's outermost material becomes R, G, B (sRGB) at OPACITY.
 */
void mak4_popup_material_install(double r, double g, double b, double opacity);
/* Restore every changed material and stop watching popups. */
void mak4_popup_material_remove(void);
#ifdef __cplusplus
}
#endif
#endif
