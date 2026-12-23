/* Registry and lifecycle coordinator for System Tray and panel applets. */
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <stddef.h>
#include <string.h>

#include "../menubar/menubar-items.h"
#include "../util.h"
#include "tray-applets.h"

typedef struct {
	const char *name;
	char icon[48], label[32];
} Applet;

static void (*notify)(void *);
static void *notify_ctx;
static int paused;
static unsigned wanted_mask, running_mask;

typedef struct {
	const char *name;
	unsigned bit;
	void (*start)(TrayStateChanged, void *);
	void (*stop)(void);
} Monitor;

static const Monitor monitors[] = {
	{ "battery", TRAY_MON_BATTERY, tray_battery_start, tray_battery_stop },
	{ "bluetooth", TRAY_MON_BLUETOOTH, tray_bt_start, tray_bt_stop },
	{ "energymode", TRAY_MON_ENERGYMODE, tray_energy_start,
	  tray_energy_stop },
	{ "keyboard", TRAY_MON_KEYBOARD, tray_keyboard_start,
	  tray_keyboard_stop },
	{ "nowplaying", TRAY_MON_NOWPLAYING, tray_playing_start,
	  tray_playing_stop },
	{ "sound", TRAY_MON_SOUND, tray_sound_start, tray_sound_stop },
	{ "userswitcher", TRAY_MON_USERSWITCHER, tray_user_start,
	  tray_user_stop },
	{ "wifi", TRAY_MON_WIFI, tray_wifi_start, tray_wifi_stop },
};

static Applet applets[] = {
	{ .name = "battery" },
	{ .name = "bluetooth" },
	{ .name = "controlcenter", .icon = "arrow-down" },
	{ .name = "energymode" },
	{ .name = "keyboard" },
	{ .name = "nowplaying" },
	{ .name = "sound" },
	{ .name = "userswitcher" },
	{ .name = "wifi" },
};

static Applet *
find_app(const char *nm)
{
	size_t i;

	for (i = 0; nm && i < LEN(applets); i++)
		if (!strcmp(nm, applets[i].name))
			return &applets[i];
	return NULL;
}

static void
set_app(const char *ic, const char *lb, void *ctx)
{
	Applet *a = ctx;

	if (!ic)
		ic = "";
	if (!lb)
		lb = "";
	if (strcmp(ic, a->icon) || strcmp(lb, a->label)) {
		strlcpy(a->icon, ic, sizeof(a->icon));
		strlcpy(a->label, lb, sizeof(a->label));
		if (notify)
			notify(notify_ctx);
	}
}

int
tray_applets_known(const char *nm)
{
	const struct mkd_menubar_item *it = mkd_menubar_item_find(nm);

	return it && it->placement != MKD_ITEM_CLOCK;
}

int
tray_applets_monitored(const char *nm)
{
	return find_app(nm) != NULL;
}

int
tray_applets_active(const char *nm)
{
	const char *ic = NULL, *lb = NULL;

	if (!tray_applet_state(nm, &ic, &lb))
		return 0;
	return (ic && *ic) || (lb && *lb);
}

int
tray_applet_state(const char *nm, const char **ic, const char **lb)
{
	Applet *a = find_app(nm);
	const struct mkd_menubar_item *it;

	if (a) {
		*ic = a->icon;
		*lb = a->label;
		return 1;
	}
	it = mkd_menubar_item_find(nm);
	if (!it || it->placement == MKD_ITEM_CLOCK || !it->default_icon ||
	    !*it->default_icon)
		return 0;
	*ic = it->default_icon;
	*lb = "";
	return 1;
}

unsigned
tray_applet_mon_bit(const char *nm)
{
	size_t i;

	for (i = 0; nm && i < LEN(monitors); i++)
		if (!strcmp(nm, monitors[i].name))
			return monitors[i].bit;
	return 0;
}

static void
sync_monitors(unsigned target, int clear_stopped)
{
	size_t i;

	for (i = 0; i < LEN(monitors); i++) {
		unsigned b = monitors[i].bit;
		int want = (target & b) != 0;
		int have = (running_mask & b) != 0;

		if (want && !have) {
			running_mask |= b;
			monitors[i].start(set_app, find_app(monitors[i].name));
		} else if (!want && have) {
			running_mask &= ~b;
			monitors[i].stop();
			if (clear_stopped) {
				Applet *a = find_app(monitors[i].name);

				if (a) {
					a->icon[0] = '\0';
					a->label[0] = '\0';
				}
			}
		}
	}
}

void
tray_applets_watch_mask(const char *artdir, unsigned mask,
                        void (*changed)(void *), void *ctx)
{
	tray_applets_unwatch();
	tray_art_root(artdir);
	wanted_mask = mask & TRAY_MON_ALL;
	paused = 0;
	sync_monitors(wanted_mask, 0);
	notify = changed;
	notify_ctx = ctx;
}

void
tray_applets_watch(const char *artdir, void (*changed)(void *), void *ctx)
{
	tray_applets_watch_mask(artdir, TRAY_MON_ALL, changed, ctx);
}

void
tray_applets_set_wanted(unsigned mask)
{
	wanted_mask = mask & TRAY_MON_ALL;
	if (!notify || paused)
		return;
	sync_monitors(wanted_mask, 1);
}

void
tray_applets_pause(void)
{
	if (!notify || paused)
		return;
	paused = 1;
	sync_monitors(0, 0);
}

void
tray_applets_resume(void)
{
	if (!notify || !paused)
		return;
	paused = 0;
	sync_monitors(wanted_mask, 0);
}

void
tray_applets_unwatch(void)
{
	size_t i;

	paused = 0;
	wanted_mask = 0;
	sync_monitors(0, 0);
	for (i = 0; i < LEN(applets); i++) {
		if (!strcmp(applets[i].name, "controlcenter"))
			continue;
		applets[i].icon[0] = '\0';
		applets[i].label[0] = '\0';
	}
	notify = NULL;
	notify_ctx = NULL;
}
