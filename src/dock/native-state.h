/* Native Dock geometry, managed spaces count, and spring-loading preferences.
 */
struct mak4_dock_geometry {
	CGRect frame;
	int32_t reason, orientation;
};
struct mak4_spring_preferences {
	int enabled, available;
	float delay;
	CFNotificationCenterRef center;
	CFStringRef notification;
};
int mak4_dock_geometry_read(struct mak4_dock_geometry *geometry);
int mak4_dock_workspace_count(CFArrayRef displays, int32_t *count);
int mak4_dock_workspace_read(int32_t *count);
void mak4_spring_init(struct mak4_spring_preferences *state);
void mak4_spring_update(struct mak4_spring_preferences *state,
                        CFTypeRef enabled, CFTypeRef delay);
int mak4_spring_refresh(struct mak4_spring_preferences *state);
int mak4_spring_start(struct mak4_spring_preferences *state,
                      CFStringRef notification);
void mak4_spring_stop(struct mak4_spring_preferences *state);
