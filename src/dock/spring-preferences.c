#include <CoreFoundation/CoreFoundation.h>
#include <string.h>

#include "spring-preferences.h"

void mak4_spring_init(struct mak4_spring_preferences *s) { memset(s, 0, sizeof(*s)); s->enabled = 1; s->delay = 0.668f; }

void mak4_spring_update(struct mak4_spring_preferences *s, CFTypeRef enabled, CFTypeRef delay) {
	float value = 0;
	if (enabled && CFGetTypeID(enabled) == CFBooleanGetTypeID()) s->enabled = CFBooleanGetValue(enabled);
	s->delay = 0.668f;
	if (delay && CFGetTypeID(delay) == CFNumberGetTypeID()) {
		(void)CFNumberGetValue(delay, kCFNumberFloat32Type, &value);
		s->delay = value + value;
		if ((double)s->delay < 0.2) s->delay = 0.2f;
	}
}

int mak4_spring_refresh(struct mak4_spring_preferences *s) {
	CFTypeRef enabled, delay;
	if (!CFPreferencesSynchronize(kCFPreferencesAnyApplication, kCFPreferencesCurrentUser, kCFPreferencesAnyHost)) { s->available = 0; return 0; }
	enabled = CFPreferencesCopyValue(CFSTR("com.apple.springing.enabled"), kCFPreferencesAnyApplication, kCFPreferencesCurrentUser, kCFPreferencesAnyHost);
	delay = CFPreferencesCopyValue(CFSTR("com.apple.springing.delay"), kCFPreferencesAnyApplication, kCFPreferencesCurrentUser, kCFPreferencesAnyHost);
	mak4_spring_update(s, enabled, delay);
	if (enabled) CFRelease(enabled);
	if (delay) CFRelease(delay);
	s->available = 1;
	return 1;
}

static void changed(CFNotificationCenterRef c, void *obs, CFStringRef n, const void *o, CFDictionaryRef i) {
	(void)c; (void)n; (void)o; (void)i; mak4_spring_refresh(obs);
}

int mak4_spring_start(struct mak4_spring_preferences *s, CFStringRef notification) {
	mak4_spring_stop(s);
	if (!(s->center = CFNotificationCenterGetDistributedCenter())) return 0;
	if (!(s->notification = CFStringCreateCopy(NULL, notification))) { s->center = NULL; return 0; }
	CFNotificationCenterAddObserver(s->center, s, changed, s->notification, NULL, CFNotificationSuspensionBehaviorDeliverImmediately);
	return mak4_spring_refresh(s);
}

void mak4_spring_stop(struct mak4_spring_preferences *s) {
	if (s->center && s->notification) CFNotificationCenterRemoveObserver(s->center, s, s->notification, NULL);
	if (s->notification) CFRelease(s->notification);
	s->notification = NULL; s->center = NULL; s->available = 0;
}
