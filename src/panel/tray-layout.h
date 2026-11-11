#ifndef MAK4_TRAY_LAYOUT_H
#define MAK4_TRAY_LAYOUT_H

/* Requires Foundation/Foundation.h. */
#ifdef __cplusplus
extern "C" {
#endif
void mak4_tray_add_keyboard(NSMutableArray *groups, int enabled);
/*
 * Every owner's surfaces, in order, with the cell Plasma's system tray gives
 * each one at thickness; width receives the tray's width.
 */
NSArray *mak4_tray_layout(NSArray *groups, int thickness, double *width);
#ifdef __cplusplus
}
#endif
#endif
