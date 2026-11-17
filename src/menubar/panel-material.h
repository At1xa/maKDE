#ifndef MAK4_PANEL_MATERIAL_H
#define MAK4_PANEL_MATERIAL_H

/* Requires CoreGraphics and objc/objc.h. */

#ifdef __cplusplus
extern "C" {
#endif

int mak4_panel_material_install(id view);
int mak4_panel_material_configure(id view, int strength, int saturation,
    CGImageRef mask, CGSize size, CGFloat scale);
int mak4_panel_material_fill(id view, CGColorRef color);
int mak4_panel_material_remove(id view);
int mak4_panel_material_owned(id view);
void mak4_panel_material_refresh(id root);

#ifdef __cplusplus
}
#endif
#endif
