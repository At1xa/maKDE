/* Battery, Energy Mode, and Fast User Switching state monitors. */
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <math.h>
#include <notify.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <pwd.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "../menubar/battery-icon.h"
#include "../objc.h"
#include "tray-applets.h"

extern CFTypeRef IOPSCopyPowerSourcesInfo(void);
extern CFArrayRef IOPSCopyPowerSourcesList(CFTypeRef);
extern CFDictionaryRef IOPSGetPowerSourceDescription(CFTypeRef, CFTypeRef);

static const char *const bat_ev[3] = {
	"com.apple.system.powersources.percent",
	"com.apple.system.powersources.source",
	"com.apple.system.powersources.attach"
};
static int bat_tok[3], bat_on, bat_q;
static TrayStateChanged bat_cb, eng_cb, usr_cb;
static void *bat_ctx, *eng_ctx, *usr_ctx;
static id eng_obs;
static int usr_on;

void
tray_battery_read(char *ic, size_t isz, char *lb, size_t lsz)
{
	CFTypeRef info = IOPSCopyPowerSourcesInfo();
	CFArrayRef list = info ? IOPSCopyPowerSourcesList(info) : NULL;
	CFIndex i, n = list ? CFArrayGetCount(list) : 0;
	CFStringRef cc = CFSTR("com.apple.controlcenter");
	CFPropertyListRef pv;
	int found = 0, sh = 0;

	snprintf(lb, lsz, "%s", "");
	for (i = 0; i < n && !found; i++) {
		CFDictionaryRef s = IOPSGetPowerSourceDescription(
			info, CFArrayGetValueAtIndex(list, i));
		CFStringRef t =
			s ? CFDictionaryGetValue(s, CFSTR("Type")) : NULL;
		CFStringRef st;
		CFNumberRef num;
		int cur = 0, max = 100, pct;

		if (!t || !CFEqual(t, CFSTR("InternalBattery")))
			continue;
		if ((num = CFDictionaryGetValue(s, CFSTR("Current Capacity"))))
			CFNumberGetValue(num, kCFNumberIntType, &cur);
		if ((num = CFDictionaryGetValue(s, CFSTR("Max Capacity"))))
			CFNumberGetValue(num, kCFNumberIntType, &max);
		st = CFDictionaryGetValue(s, CFSTR("Power Source State"));
		pct = max > 0 ? (int)lround(cur * 100.0 / max) : 0;
		battery_icon(1, pct, st && CFEqual(st, CFSTR("AC Power")), ic,
		             isz);
		if ((pv = CFPreferencesCopyValue(
			     CFSTR("BatteryShowPercentage"), cc,
			     kCFPreferencesCurrentUser,
			     kCFPreferencesCurrentHost))) {
			if (CFGetTypeID(pv) == CFBooleanGetTypeID())
				sh = CFBooleanGetValue(pv);
			else if (CFGetTypeID(pv) == CFNumberGetTypeID())
				CFNumberGetValue(pv, kCFNumberIntType, &sh);
			CFRelease(pv);
		}
		if (sh)
			snprintf(lb, lsz, "%d%%", pct);
		found = 1;
	}
	if (!found)
		battery_icon(0, 0, 0, ic, isz);
	if (list)
		CFRelease(list);
	if (info)
		CFRelease(info);
}

static void
bat_post(void)
{
	if (bat_q)
		return;
	bat_q = 1;
	dispatch_async(dispatch_get_main_queue(), ^{
	  char ic[32], lb[16];

	  bat_q = 0;
	  if (bat_on && bat_cb) {
		  tray_battery_read(ic, sizeof(ic), lb, sizeof(lb));
		  bat_cb(ic, lb, bat_ctx);
	  }
	});
}

void
tray_battery_start(TrayStateChanged cb, void *ctx)
{
	char ic[32], lb[16];
	size_t i;

	tray_battery_stop();
	bat_cb = cb;
	bat_ctx = ctx;
	tray_battery_read(ic, sizeof(ic), lb, sizeof(lb));
	if (bat_cb)
		bat_cb(ic, lb, bat_ctx);
	for (i = 0; i < 3; i++) {
		if (notify_register_dispatch(bat_ev[i], &bat_tok[i],
		                             dispatch_get_main_queue(),
		                             ^(int t) {
					       (void)t;
					       bat_post();
					     })) {
			while (i--)
				notify_cancel(bat_tok[i]);
			return;
		}
	}
	bat_on = 1;
}

void
tray_battery_stop(void)
{
	size_t i;

	if (bat_on) {
		bat_on = 0;
		for (i = 0; i < 3; i++)
			notify_cancel(bat_tok[i]);
	}
	bat_cb = NULL;
	bat_ctx = NULL;
}

const char *
tray_energy_icon(int low_power)
{
	return low_power ? "battery-profile-powersave" : "speedometer";
}

static void
eng_report(void)
{
	id pi;
	int lp = 0;

	if (!eng_cb)
		return;
	if ((pi = MC("NSProcessInfo", "processInfo")) &&
	    mkd_responds(pi, "isLowPowerModeEnabled"))
		lp = MB(pi, "isLowPowerModeEnabled") != 0;
	eng_cb(tray_energy_icon(lp), "", eng_ctx);
}

void
tray_energy_start(TrayStateChanged cb, void *ctx)
{
	id nc = mkd_nc(), mq = MC("NSOperationQueue", "mainQueue");

	tray_energy_stop();
	eng_cb = cb;
	eng_ctx = ctx;
	if (nc)
		mkd_assign(&eng_obs,
		           mkd_addobs(nc,
		                      STR("NSProcessInfoPowerStateDidChangeNo"
		                          "tification"),
		                      nil, mq, ^(id note) {
					(void)note;
					eng_report();
				      }));
	eng_report();
}

void
tray_energy_stop(void)
{
	if (eng_obs) {
		MV1(mkd_nc(), "removeObserver:", id, eng_obs);
		mkd_assign(&eng_obs, nil);
	}
	eng_cb = NULL;
	eng_ctx = NULL;
}

void
tray_user_format(int style, const char *full, const char *acct, char *ic,
                 size_t isz, char *lb, size_t lsz)
{
	const char *chosen = "";

	if (ic && isz)
		snprintf(ic, isz, "%s", "user-identity");
	if (!lb || !lsz)
		return;
	if (style == 0)
		chosen = full && *full ? full : (acct ? acct : "");
	else if (style == 1)
		chosen = acct ? acct : "";
	snprintf(lb, lsz, "%s", chosen);
}

static void
usr_report(void)
{
	char full[64] = "", acct[64] = "", ic[32], lb[32];
	struct passwd *pw;
	CFPropertyListRef pv;
	int style = 2;
	char *comma;

	if (!usr_cb)
		return;
	if ((pv = CFPreferencesCopyValue(
		     CFSTR("userMenuExtraStyle"), kCFPreferencesAnyApplication,
		     kCFPreferencesCurrentUser, kCFPreferencesAnyHost))) {
		if (CFGetTypeID(pv) == CFNumberGetTypeID())
			CFNumberGetValue(pv, kCFNumberIntType, &style);
		CFRelease(pv);
	}
	if ((pw = getpwuid(getuid()))) {
		if (pw->pw_name)
			snprintf(acct, sizeof(acct), "%s", pw->pw_name);
		if (pw->pw_gecos) {
			snprintf(full, sizeof(full), "%s", pw->pw_gecos);
			if ((comma = strchr(full, ',')))
				*comma = '\0';
		}
	}
	tray_user_format(style, full, acct, ic, sizeof(ic), lb, sizeof(lb));
	usr_cb(ic, lb, usr_ctx);
}

static void
usr_note(CFNotificationCenterRef c, void *o, CFNotificationName n,
         const void *obj, CFDictionaryRef info)
{
	(void)c;
	(void)o;
	(void)n;
	(void)obj;
	(void)info;
	if (usr_on)
		usr_report();
}

void
tray_user_start(TrayStateChanged cb, void *ctx)
{
	CFNotificationCenterRef c = CFNotificationCenterGetDistributedCenter();

	tray_user_stop();
	usr_cb = cb;
	usr_ctx = ctx;
	usr_on = 1;
	CFNotificationCenterAddObserver(
		c, &usr_on, usr_note,
		CFSTR("com.apple.usermenuextra.styledidchange"), NULL,
		CFNotificationSuspensionBehaviorDeliverImmediately);
	usr_report();
}

void
tray_user_stop(void)
{
	CFNotificationCenterRef c = CFNotificationCenterGetDistributedCenter();

	if (!usr_on)
		return;
	usr_on = 0;
	CFNotificationCenterRemoveObserver(
		c, &usr_on, CFSTR("com.apple.usermenuextra.styledidchange"),
		NULL);
	usr_cb = NULL;
	usr_ctx = NULL;
}
