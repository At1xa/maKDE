#include <Carbon/Carbon.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "tray-keyboard.h"

static TrayKeyboardChanged changed;
static void *changedcontext;
static int watching;

size_t tray_keyboard_count(void) {
	const void *keys[] = { kTISPropertyInputSourceCategory, kTISPropertyInputSourceIsSelectCapable };
	const void *vals[] = { kTISCategoryKeyboardInputSource, kCFBooleanTrue };
	CFDictionaryRef filter = CFDictionaryCreate(NULL, keys, vals, 2,
	    &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	CFArrayRef sources;
	size_t count = 0;
	if (!filter) return 0;
	if ((sources = TISCreateInputSourceList(filter, false))) { count = (size_t)CFArrayGetCount(sources); CFRelease(sources); }
	CFRelease(filter);
	return count;
}

void tray_keyboard_format(size_t sources, const char *lang, char *icon, size_t isz, char *label, size_t lsz) {
	char *dash;
	int has = 0;
	if (icon && isz) icon[0] = '\0';
	if (label && lsz) label[0] = '\0';
	if (sources <= 1) return;
	if (lang && *lang) {
		if (label && lsz) {
			snprintf(label, lsz, "%s", lang);
			if ((dash = strchr(label, '-'))) *dash = '\0';
			has = label[0] != '\0';
		} else has = lang[0] != '-';
	}
	if (icon && isz) snprintf(icon, isz, "%s", has ? "" : "input-keyboard");
}

void tray_keyboard_read(char *icon, size_t isz, char *label, size_t lsz) {
	TISInputSourceRef src;
	char raw[64] = "";
	size_t count = tray_keyboard_count();
	if (count > 1 && (src = TISCopyCurrentKeyboardInputSource())) {
		CFArrayRef langs = TISGetInputSourceProperty(src, kTISPropertyInputSourceLanguages);
		if (langs && CFArrayGetCount(langs) &&
		    !CFStringGetCString(CFArrayGetValueAtIndex(langs, 0), raw, sizeof(raw), kCFStringEncodingUTF8))
			raw[0] = '\0';
		CFRelease(src);
	}
	tray_keyboard_format(count, raw, icon, isz, label, lsz);
}

static void report(void) {
	char icon[32], label[16];
	tray_keyboard_read(icon, sizeof(icon), label, sizeof(label));
	changed(icon, label, changedcontext);
}

static void notified(CFNotificationCenterRef c, void *o, CFNotificationName n, const void *obj, CFDictionaryRef info) {
	(void)c; (void)o; (void)n; (void)obj; (void)info;
	if (watching) report();
}

void tray_keyboard_start(TrayKeyboardChanged cb, void *ctx) {
	CFNotificationCenterRef c = CFNotificationCenterGetDistributedCenter();
	tray_keyboard_stop();
	changed = cb; changedcontext = ctx; watching = 1;
	CFNotificationCenterAddObserver(c, &watching, notified, kTISNotifySelectedKeyboardInputSourceChanged, NULL,
	    CFNotificationSuspensionBehaviorDeliverImmediately);
	CFNotificationCenterAddObserver(c, &watching, notified, kTISNotifyEnabledKeyboardInputSourcesChanged, NULL,
	    CFNotificationSuspensionBehaviorDeliverImmediately);
	report();
}

void tray_keyboard_stop(void) {
	CFNotificationCenterRef c = CFNotificationCenterGetDistributedCenter();
	if (!watching) return;
	watching = 0;
	CFNotificationCenterRemoveObserver(c, &watching, kTISNotifySelectedKeyboardInputSourceChanged, NULL);
	CFNotificationCenterRemoveObserver(c, &watching, kTISNotifyEnabledKeyboardInputSourcesChanged, NULL);
}
