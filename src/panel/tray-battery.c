/*
 * The battery applet's state. notify(3) posts only when the percentage, the
 * power source or the battery set changes; one change often posts several,
 * read once together on a later main-queue turn. Control Center's
 * BatteryShowPercentage adds the percentage label, as its own item shows it.
 */
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/ps/IOPSKeys.h>
#include <IOKit/ps/IOPowerSources.h>
#include <dispatch/dispatch.h>
#include <math.h>
#include <notify.h>
#include <stdio.h>
#include <string.h>

#include "../menubar/battery-icon.h"
#include "tray-battery.h"

static int percentshown(void);
static void report(void *unused);
static void post(void);

static const char *names[] = {
	"com.apple.system.powersources.percent", /* kIOPSNotifyPercentChange */
	kIOPSNotifyPowerSource,
	kIOPSNotifyAttach
};
static int tokens[3];
static int watching, queued;
static TrayBatteryChanged changed;
static void *changedcontext;

static int
percentshown(void)
{
	CFPropertyListRef value;
	int shown = 0;

	CFPreferencesAppSynchronize(CFSTR("com.apple.controlcenter"));
	value = CFPreferencesCopyValue(CFSTR("BatteryShowPercentage"),
	    CFSTR("com.apple.controlcenter"), kCFPreferencesCurrentUser,
	    kCFPreferencesCurrentHost);
	if (!value)
		return 0;
	if (CFGetTypeID(value) == CFBooleanGetTypeID())
		shown = CFBooleanGetValue(value);
	else if (CFGetTypeID(value) == CFNumberGetTypeID())
		CFNumberGetValue(value, kCFNumberIntType, &shown);
	CFRelease(value);
	return shown != 0;
}

void
tray_battery_read(char *icon, size_t iconsize, char *label, size_t labelsize)
{
	CFTypeRef info;
	CFArrayRef list;
	CFDictionaryRef source;
	CFStringRef type, state;
	CFNumberRef number;
	CFIndex i, n;
	int current, max, percent, found = 0;

	snprintf(label, labelsize, "%s", "");
	info = IOPSCopyPowerSourcesInfo();
	list = info ? IOPSCopyPowerSourcesList(info) : NULL;
	n = list ? CFArrayGetCount(list) : 0;
	for (i = 0; i < n && !found; i++) {
		source = IOPSGetPowerSourceDescription(info,
		    CFArrayGetValueAtIndex(list, i));
		type = source ? CFDictionaryGetValue(source,
		    CFSTR(kIOPSTypeKey)) : NULL;
		if (!type || !CFEqual(type, CFSTR(kIOPSInternalBatteryType)))
			continue;
		current = 0;
		max = 100;
		if ((number = CFDictionaryGetValue(source,
		    CFSTR(kIOPSCurrentCapacityKey))))
			CFNumberGetValue(number, kCFNumberIntType, &current);
		if ((number = CFDictionaryGetValue(source,
		    CFSTR(kIOPSMaxCapacityKey))))
			CFNumberGetValue(number, kCFNumberIntType, &max);
		state = CFDictionaryGetValue(source,
		    CFSTR(kIOPSPowerSourceStateKey));
		percent = max > 0 ? (int)lround(current * 100.0 / max) : 0;
		battery_icon(1, percent, state &&
		    CFEqual(state, CFSTR(kIOPSACPowerValue)), icon, iconsize);
		if (percentshown())
			snprintf(label, labelsize, "%d%%", percent);
		found = 1;
	}
	if (!found)
		battery_icon(0, 0, 0, icon, iconsize);
	if (list)
		CFRelease(list);
	if (info)
		CFRelease(info);
}

static void
report(void *unused)
{
	char icon[32], label[16];

	(void)unused;
	queued = 0;
	if (!watching)
		return;
	tray_battery_read(icon, sizeof(icon), label, sizeof(label));
	changed(icon, label, changedcontext);
}

static void
post(void)
{
	if (queued)
		return;
	queued = 1;
	dispatch_async_f(dispatch_get_main_queue(), NULL, report);
}

int
tray_battery_start(TrayBatteryChanged callback, void *context)
{
	size_t i;

	tray_battery_stop();
	changed = callback;
	changedcontext = context;
	for (i = 0; i < sizeof(names) / sizeof(names[0]); i++)
		if (notify_register_dispatch(names[i], &tokens[i],
		    dispatch_get_main_queue(), ^(int token) {
			(void)token;
			post();
		    }) != NOTIFY_STATUS_OK) {
			while (i--)
				notify_cancel(tokens[i]);
			return -1;
		}
	watching = 1;
	post();
	return 0;
}

void
tray_battery_stop(void)
{
	size_t i;

	if (!watching)
		return;
	for (i = 0; i < sizeof(names) / sizeof(names[0]); i++)
		notify_cancel(tokens[i]);
	watching = 0;
}
