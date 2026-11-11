/*
 * The keyboard applet's state: the selected input source, read once per
 * change notification. HIToolbox posts it through the distributed center,
 * which delivers on the main run loop, where Text Input Sources must be
 * read.
 */
#include <Carbon/Carbon.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "tray-keyboard.h"

static void notified(CFNotificationCenterRef center, void *observer,
    CFNotificationName name, const void *object, CFDictionaryRef info);
static void report(void);

static TrayKeyboardChanged changed;
static void *changedcontext;
static int watching;

size_t
tray_keyboard_count(void)
{
	const void *keys[] = {
		kTISPropertyInputSourceCategory,
		kTISPropertyInputSourceIsSelectCapable
	};
	const void *values[] = {
		kTISCategoryKeyboardInputSource,
		kCFBooleanTrue
	};
	CFDictionaryRef filter;
	CFArrayRef sources;
	size_t count = 0;

	if (!(filter = CFDictionaryCreate(NULL, keys, values, 2,
	    &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks)))
		return 0;
	if ((sources = TISCreateInputSourceList(filter, false))) {
		count = (size_t)CFArrayGetCount(sources);
		CFRelease(sources);
	}
	CFRelease(filter);
	return count;
}

void
tray_keyboard_format(size_t sources, const char *language, char *icon,
    size_t iconsize, char *label, size_t labelsize)
{
	char *dash;

	snprintf(icon, iconsize, "%s", "");
	snprintf(label, labelsize, "%s", "");
	if (sources <= 1)
		return;
	if (language && *language) {
		snprintf(label, labelsize, "%s", language);
		if ((dash = strchr(label, '-')))
			*dash = '\0';
	}
	snprintf(icon, iconsize, "%s", *label ? "" : "input-keyboard");
}

void
tray_keyboard_read(char *icon, size_t iconsize, char *label,
    size_t labelsize)
{
	TISInputSourceRef source;
	CFArrayRef languages;
	CFStringRef language;
	char raw[64] = "";
	size_t count = tray_keyboard_count();

	if (count > 1 && (source = TISCopyCurrentKeyboardInputSource())) {
		languages = TISGetInputSourceProperty(source,
		    kTISPropertyInputSourceLanguages);
		if (languages && CFArrayGetCount(languages)) {
			language = CFArrayGetValueAtIndex(languages, 0);
			if (!CFStringGetCString(language, raw, sizeof(raw),
			    kCFStringEncodingUTF8))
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
notified(CFNotificationCenterRef center, void *observer,
    CFNotificationName name, const void *object, CFDictionaryRef info)
{
	(void)center;
	(void)observer;
	(void)name;
	(void)object;
	(void)info;
	if (watching)
		report();
}

void
tray_keyboard_start(TrayKeyboardChanged callback, void *context)
{
	CFNotificationCenterRef center;

	tray_keyboard_stop();
	changed = callback;
	changedcontext = context;
	watching = 1;
	center = CFNotificationCenterGetDistributedCenter();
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
	CFNotificationCenterRef center;

	if (!watching)
		return;
	watching = 0;
	center = CFNotificationCenterGetDistributedCenter();
	CFNotificationCenterRemoveObserver(center, &watching,
	    kTISNotifySelectedKeyboardInputSourceChanged, NULL);
	CFNotificationCenterRemoveObserver(center, &watching,
	    kTISNotifyEnabledKeyboardInputSourcesChanged, NULL);
}
