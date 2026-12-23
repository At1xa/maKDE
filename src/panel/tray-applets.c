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

static void
start_monitors(void)
{
	tray_battery_start(set_app, find_app("battery"));
	tray_energy_start(set_app, find_app("energymode"));
	tray_keyboard_start(set_app, find_app("keyboard"));
	tray_playing_start(set_app, find_app("nowplaying"));
	tray_sound_start(set_app, find_app("sound"));
	tray_user_start(set_app, find_app("userswitcher"));
	tray_radios_start(set_app, find_app("wifi"), set_app,
	                  find_app("bluetooth"));
}

static void
stop_monitors(void)
{
	tray_battery_stop();
	tray_energy_stop();
	tray_keyboard_stop();
	tray_playing_stop();
	tray_sound_stop();
	tray_user_stop();
	tray_radios_stop();
}

void
tray_applets_watch(const char *artdir, void (*changed)(void *), void *ctx)
{
	tray_applets_unwatch();
	tray_art_root(artdir);
	start_monitors();
	notify = changed;
	notify_ctx = ctx;
	paused = 0;
}

void
tray_applets_pause(void)
{
	if (!notify || paused)
		return;
	paused = 1;
	stop_monitors();
}

void
tray_applets_resume(void)
{
	if (!notify || !paused)
		return;
	paused = 0;
	start_monitors();
}

void
tray_applets_unwatch(void)
{
	size_t i;

	paused = 0;
	stop_monitors();
	for (i = 0; i < LEN(applets); i++) {
		if (!strcmp(applets[i].name, "controlcenter"))
			continue;
		applets[i].icon[0] = '\0';
		applets[i].label[0] = '\0';
	}
	notify = NULL;
	notify_ctx = NULL;
}
