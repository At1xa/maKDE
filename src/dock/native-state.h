/* Native Dock geometry, managed spaces count, and spring-loading preferences.
 */
struct mkd_dock_geometry {
	CGRect frame;
	int32_t reason, orientation;
};
struct mkd_spring_preferences {
	int enabled, available;
	float delay;
	CFNotificationCenterRef center;
	CFStringRef notification;
};
int mkd_dock_geometry_read(struct mkd_dock_geometry *geometry);
int mkd_dock_workspace_count(CFArrayRef displays, int32_t *count);
int mkd_dock_workspace_read(int32_t *count);
void mkd_spring_init(struct mkd_spring_preferences *state);
void mkd_spring_update(struct mkd_spring_preferences *state,
                        CFTypeRef enabled, CFTypeRef delay);
int mkd_spring_refresh(struct mkd_spring_preferences *state);
int mkd_spring_start(struct mkd_spring_preferences *state,
                      CFStringRef notification);
void mkd_spring_stop(struct mkd_spring_preferences *state);
