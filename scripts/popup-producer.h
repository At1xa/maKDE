#ifndef MAK4_POPUP_MATERIAL_H
#define MAK4_POPUP_MATERIAL_H

#include <objc/objc.h>
#include <CoreGraphics/CoreGraphics.h>

#ifdef __cplusplus
extern "C" {
#endif

void mak4_popup_material_install(double r, double g, double b, double opacity);
int mak4_popup_material_present(id menu, id item, CGPoint point, id view);
void mak4_popup_material_remove(void);

#ifdef __cplusplus
}
#endif
#endif
