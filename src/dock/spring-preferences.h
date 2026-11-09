#ifndef MAK4_SPRING_PREFERENCES_H
#define MAK4_SPRING_PREFERENCES_H

/* Requires CoreFoundation. Calls and notifications share one run loop. */
struct mak4_spring_preferences {
	int enabled, available;
	float delay;
	CFNotificationCenterRef center;
	CFStringRef notification;
};
#ifdef __cplusplus
extern "C" {
#endif
void mak4_spring_init(struct mak4_spring_preferences *state);
void mak4_spring_update(struct mak4_spring_preferences *state,
    CFTypeRef enabled, CFTypeRef delay);
int mak4_spring_refresh(struct mak4_spring_preferences *state);
int mak4_spring_start(struct mak4_spring_preferences *state,
    CFStringRef notification);
void mak4_spring_stop(struct mak4_spring_preferences *state);
#ifdef __cplusplus
}
#endif
#endif
