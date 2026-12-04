#ifndef MAK4_TRAY_LAYOUT_H
#define MAK4_TRAY_LAYOUT_H

/* Requires Foundation/Foundation.h in Objective-C, or objc/runtime.h in C. */
#ifdef __OBJC__
void mak4_tray_add_keyboard(NSMutableArray *groups, int enabled);
/*
 * Every owner's surfaces, in order, with the cell Plasma's system tray gives
 * each one at thickness; width receives the tray's width.
 */
NSArray *mak4_tray_layout(NSArray *groups, int thickness, double *width);
#else
void mak4_tray_add_keyboard(id groups, int enabled);
id mak4_tray_layout(id groups, int thickness, double *width);
#endif
#endif
