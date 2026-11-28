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

static const char *names[] = { "com.apple.system.powersources.percent", kIOPSNotifyPowerSource, kIOPSNotifyAttach };
static int tokens[3], watching, queued;
static TrayBatteryChanged changed;
static void *changedcontext;

static int percentshown(void) {
	CFPropertyListRef v;
	int shown = 0;
	CFPreferencesAppSynchronize(CFSTR("com.apple.controlcenter"));
	v = CFPreferencesCopyValue(CFSTR("BatteryShowPercentage"), CFSTR("com.apple.controlcenter"),
	    kCFPreferencesCurrentUser, kCFPreferencesCurrentHost);
	if (!v) return 0;
	if (CFGetTypeID(v) == CFBooleanGetTypeID()) shown = CFBooleanGetValue(v);
	else if (CFGetTypeID(v) == CFNumberGetTypeID()) CFNumberGetValue(v, kCFNumberIntType, &shown);
	CFRelease(v);
	return shown != 0;
}

void tray_battery_read(char *icon, size_t isz, char *label, size_t lsz) {
	CFTypeRef info = IOPSCopyPowerSourcesInfo();
	CFArrayRef list = info ? IOPSCopyPowerSourcesList(info) : NULL;
	CFIndex n = list ? CFArrayGetCount(list) : 0;
	int found = 0;
	snprintf(label, lsz, "%s", "");
	for (CFIndex i = 0; i < n && !found; i++) {
		CFDictionaryRef src = IOPSGetPowerSourceDescription(info, CFArrayGetValueAtIndex(list, i));
		CFStringRef type = src ? CFDictionaryGetValue(src, CFSTR(kIOPSTypeKey)) : NULL, state;
		CFNumberRef num;
		int cur = 0, max = 100, pct;
		if (!type || !CFEqual(type, CFSTR(kIOPSInternalBatteryType))) continue;
		if ((num = CFDictionaryGetValue(src, CFSTR(kIOPSCurrentCapacityKey)))) CFNumberGetValue(num, kCFNumberIntType, &cur);
		if ((num = CFDictionaryGetValue(src, CFSTR(kIOPSMaxCapacityKey)))) CFNumberGetValue(num, kCFNumberIntType, &max);
		state = CFDictionaryGetValue(src, CFSTR(kIOPSPowerSourceStateKey));
		pct = max > 0 ? (int)lround(cur * 100.0 / max) : 0;
		battery_icon(1, pct, state && CFEqual(state, CFSTR(kIOPSACPowerValue)), icon, isz);
		if (percentshown()) snprintf(label, lsz, "%d%%", pct);
		found = 1;
	}
	if (!found) battery_icon(0, 0, 0, icon, isz);
	if (list) CFRelease(list);
	if (info) CFRelease(info);
}

static void report(void *unused) {
	char icon[32], label[16];
	(void)unused; queued = 0;
	if (!watching) return;
	tray_battery_read(icon, sizeof(icon), label, sizeof(label));
	changed(icon, label, changedcontext);
}

static void post(void) { if (!queued) { queued = 1; dispatch_async_f(dispatch_get_main_queue(), NULL, report); } }

int tray_battery_start(TrayBatteryChanged cb, void *ctx) {
	tray_battery_stop();
	changed = cb; changedcontext = ctx;
	for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++)
		if (notify_register_dispatch(names[i], &tokens[i], dispatch_get_main_queue(), ^(int t) { (void)t; post(); }) != NOTIFY_STATUS_OK) {
			while (i--) notify_cancel(tokens[i]);
			return -1;
		}
	watching = 1; post();
	return 0;
}

void tray_battery_stop(void) {
	if (!watching) return;
	for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) notify_cancel(tokens[i]);
	watching = 0;
}
