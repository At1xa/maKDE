/* Requires Foundation/Foundation.h in Objective-C, or objc/runtime.h in C. */
#ifdef __OBJC__
void mak4_tray_add_keyboard(NSMutableArray *groups, int enabled);
NSArray *mak4_tray_layout(NSArray *groups, int thickness, double *width);
#else
void mak4_tray_add_keyboard(id groups, int enabled);
id mak4_tray_layout(id groups, int thickness, double *width);
#endif
