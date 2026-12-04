#ifndef MAK4_PANEL_MATERIAL_H
#define MAK4_PANEL_MATERIAL_H

#include "panel-blur.h"

/* Requires CoreGraphics and objc/objc.h. */

int mak4_panel_material_install(id view);
int mak4_panel_material_configure(id view, int strength,
    struct mak4_contrast contrast, CGImageRef mask, CGSize size,
    CGFloat scale);
int mak4_panel_material_resize(id view, CGSize size);
int mak4_panel_material_fill(id view, CGColorRef color);
int mak4_panel_material_remove(id view);
int mak4_panel_material_owned(id view);
void mak4_panel_material_refresh(id root);

#endif
