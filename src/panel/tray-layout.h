/* Requires Foundation/Foundation.h in Objective-C, or objc/runtime.h in C. */
#ifdef __OBJC__
void mkd_tray_add_keyboard(NSMutableArray *groups, int enabled);
NSArray *mkd_tray_layout(NSArray *groups, int thickness, double *width);
#else
void mkd_tray_add_keyboard(id groups, int enabled);
id mkd_tray_layout(id groups, int thickness, double *width);
#endif
