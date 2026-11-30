/* Requires Foundation/Foundation.h in Objective-C, or objc/runtime.h in C. */
#ifdef __OBJC__
struct MkdTrayLayoutConfig {
	int icon_spacing, scale_to_fit, reverse_order, show_all;
	NSArray *hidden_items, *shown_items;
};
void mkd_tray_add_keyboard(NSMutableArray *groups, int enabled);
NSArray *mkd_tray_layout_fit_cfg(NSArray *groups, int thickness,
                                 double max_width,
                                 const struct MkdTrayLayoutConfig *cfg,
                                 double *width);
NSArray *mkd_tray_layout_fit(NSArray *groups, int thickness, double max_width,
                             double *width);
NSArray *mkd_tray_layout(NSArray *groups, int thickness, double *width);
#else
struct MkdTrayLayoutConfig {
	int icon_spacing, scale_to_fit, reverse_order, show_all;
	id hidden_items, shown_items;
};
void mkd_tray_add_keyboard(id groups, int enabled);
id mkd_tray_layout_fit_cfg(id groups, int thickness, double max_width,
                           const struct MkdTrayLayoutConfig *cfg,
                           double *width);
id mkd_tray_layout_fit(id groups, int thickness, double max_width,
                       double *width);
id mkd_tray_layout(id groups, int thickness, double *width);
#endif
