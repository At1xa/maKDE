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

void
tray_keyboard_read(char *icon, size_t iconsize, char *label,
    size_t labelsize)
{
	TISInputSourceRef source;
	CFArrayRef languages;
	CFStringRef language;
	char *dash;

	snprintf(label, labelsize, "%s", "");
	if ((source = TISCopyCurrentKeyboardInputSource())) {
		languages = TISGetInputSourceProperty(source,
		    kTISPropertyInputSourceLanguages);
		if (languages && CFArrayGetCount(languages)) {
			language = CFArrayGetValueAtIndex(languages, 0);
			if (!CFStringGetCString(language, label, labelsize,
			    kCFStringEncodingUTF8))
				label[0] = '\0';
		}
		CFRelease(source);
	}
	if ((dash = strchr(label, '-')))
		*dash = '\0';
	snprintf(icon, iconsize, "%s", *label ? "" : "input-keyboard");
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
	tray_keyboard_stop();
	changed = callback;
	changedcontext = context;
	watching = 1;
	CFNotificationCenterAddObserver(
	    CFNotificationCenterGetDistributedCenter(), &watching, notified,
	    kTISNotifySelectedKeyboardInputSourceChanged, NULL,
	    CFNotificationSuspensionBehaviorDeliverImmediately);
	report();
}

void
tray_keyboard_stop(void)
{
	if (!watching)
		return;
	watching = 0;
	CFNotificationCenterRemoveObserver(
	    CFNotificationCenterGetDistributedCenter(), &watching,
	    kTISNotifySelectedKeyboardInputSourceChanged, NULL);
}
