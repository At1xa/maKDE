/* Keyboard applet state: current input source via HIToolbox/Text Input Sources. */
#include <Carbon/Carbon.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "tray-keyboard.h"

static TrayKeyboardChanged changed;
static void *changedcontext;
static int watching;

size_t
tray_keyboard_count(void)
{
	const void *keys[] = { kTISPropertyInputSourceCategory, kTISPropertyInputSourceIsSelectCapable };
	const void *values[] = { kTISCategoryKeyboardInputSource, kCFBooleanTrue };
	CFDictionaryRef filter = CFDictionaryCreate(NULL, keys, values, 2,
	    &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	CFArrayRef sources;
	size_t count = 0;

	if (!filter) return 0;
	if ((sources = TISCreateInputSourceList(filter, false))) {
		count = (size_t)CFArrayGetCount(sources);
		CFRelease(sources);
	}
	CFRelease(filter);
	return count;
}

void
tray_keyboard_format(size_t sources, const char *language, char *icon, size_t iconsize,
    char *label, size_t labelsize)
{
	char *dash;
	int has_label = 0;

	if (icon && iconsize) icon[0] = '\0';
	if (label && labelsize) label[0] = '\0';
	if (sources <= 1) return;
	if (language && *language) {
		if (label && labelsize) {
			snprintf(label, labelsize, "%s", language);
			if ((dash = strchr(label, '-'))) *dash = '\0';
			has_label = label[0] != '\0';
		} else {
			has_label = language[0] != '-';
		}
	}
	if (icon && iconsize)
		snprintf(icon, iconsize, "%s", has_label ? "" : "input-keyboard");
}

void
tray_keyboard_read(char *icon, size_t iconsize, char *label, size_t labelsize)
{
	TISInputSourceRef source;
	char raw[64] = "";
	size_t count = tray_keyboard_count();

	if (count > 1 && (source = TISCopyCurrentKeyboardInputSource())) {
		CFArrayRef langs = TISGetInputSourceProperty(source, kTISPropertyInputSourceLanguages);
		if (langs && CFArrayGetCount(langs)) {
			CFStringRef lang = CFArrayGetValueAtIndex(langs, 0);
			if (!CFStringGetCString(lang, raw, sizeof(raw), kCFStringEncodingUTF8))
				raw[0] = '\0';
		}
		CFRelease(source);
	}
	tray_keyboard_format(count, raw, icon, iconsize, label, labelsize);
}

static void
report(void)
{
	char icon[32], label[16];
	tray_keyboard_read(icon, sizeof(icon), label, sizeof(label));
	changed(icon, label, changedcontext);
}

static void
notified(CFNotificationCenterRef center, void *observer, CFNotificationName name,
    const void *object, CFDictionaryRef info)
{
	(void)center; (void)observer; (void)name; (void)object; (void)info;
	if (watching) report();
}

void
tray_keyboard_start(TrayKeyboardChanged callback, void *context)
{
	CFNotificationCenterRef center = CFNotificationCenterGetDistributedCenter();
	tray_keyboard_stop();
	changed = callback;
	changedcontext = context;
	watching = 1;
	CFNotificationCenterAddObserver(center, &watching, notified,
	    kTISNotifySelectedKeyboardInputSourceChanged, NULL,
	    CFNotificationSuspensionBehaviorDeliverImmediately);
	CFNotificationCenterAddObserver(center, &watching, notified,
	    kTISNotifyEnabledKeyboardInputSourcesChanged, NULL,
	    CFNotificationSuspensionBehaviorDeliverImmediately);
	report();
}

void
tray_keyboard_stop(void)
{
	CFNotificationCenterRef center = CFNotificationCenterGetDistributedCenter();
	if (!watching) return;
	watching = 0;
	CFNotificationCenterRemoveObserver(center, &watching,
	    kTISNotifySelectedKeyboardInputSourceChanged, NULL);
	CFNotificationCenterRemoveObserver(center, &watching,
	    kTISNotifyEnabledKeyboardInputSourcesChanged, NULL);
}
