/*
 * System applets the panel draws itself from system state, as Plasma's
 * applets draw from theirs. Their owner (Control Center) only opens its
 * module on a press.
 */
#include <CoreGraphics/CoreGraphics.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include "tray-applets.h"
#include "tray-art.h"
#include "tray-battery.h"
#include "tray-keyboard.h"
#include "tray-playing.h"
#include "tray-radios.h"
#include "tray-sound.h"

enum {
	BATTERY,
	BLUETOOTH,
	CONTROLCENTER,
	KEYBOARD,
	PLAYING,
	SOUND,
	WIFI
};

typedef struct {
	const char *name;
	char icon[32];
	char label[16];
} Applet;

struct TrayCell {
	char icon[48];
	char label[32];
	double width, height, scale;
	int hovered, drawn;
	CGColorRef color;
};

static Applet *find(const char *name);
static int samecell(const TrayCell *c, const char *icon, const char *label,
    double width, double height, double scale, int hovered,
    CGColorRef color);
static void set(Applet *a, const char *icon, const char *label);
static void batterychanged(const char *icon, const char *label,
    void *context);
static void keyboardchanged(const char *icon, const char *label,
    void *context);
static void playingchanged(const char *icon, void *context);
static void soundchanged(const char *icon, void *context);

static Applet applets[] = {
	[BATTERY] = { "battery", "", "" },
	[BLUETOOTH] = { "bluetooth", "", "" },
	[CONTROLCENTER] = { "controlcenter", "arrow-down", "" },
	[KEYBOARD] = { "keyboard", "", "" },
	[PLAYING] = { "nowplaying", "", "" },
	[SOUND] = { "sound", "", "" },
	[WIFI] = { "wifi", "", "" }
};
static void (*notify)(void *);
static void *notifycontext;

static Applet *
find(const char *name)
{
	size_t i;

	for (i = 0; name && i < sizeof(applets) / sizeof(applets[0]); i++)
		if (!strcmp(name, applets[i].name))
			return &applets[i];
	return NULL;
}

static void
set(Applet *a, const char *icon, const char *label)
{
	if (!strcmp(icon, a->icon) && !strcmp(label, a->label))
		return;
	strlcpy(a->icon, icon, sizeof(a->icon));
	strlcpy(a->label, label, sizeof(a->label));
	if (notify)
		notify(notifycontext);
}

static void
batterychanged(const char *icon, const char *label, void *context)
{
	(void)context;
	set(&applets[BATTERY], icon, label);
}

static void
keyboardchanged(const char *icon, const char *label, void *context)
{
	(void)context;
	set(&applets[KEYBOARD], icon, label);
}

static void
playingchanged(const char *icon, void *context)
{
	(void)context;
	set(&applets[PLAYING], icon, "");
}

static void
soundchanged(const char *icon, void *context)
{
	(void)context;
	set(&applets[SOUND], icon, "");
}

static void
wifichanged(const char *icon, void *context)
{
	(void)context;
	set(&applets[WIFI], icon, "");
}

static void
bluetoothchanged(const char *icon, void *context)
{
	(void)context;
	set(&applets[BLUETOOTH], icon, "");
}

int
tray_applets_known(const char *applet)
{
	return find(applet) != NULL;
}

int
tray_applets_active(const char *applet)
{
	Applet *a = find(applet);

	return a && (*a->icon || *a->label);
}

void
tray_applets_watch(const char *artdir, void (*changed)(void *),
    void *context)
{
	Applet *a;

	tray_art_root(artdir);
	notify = changed;
	notifycontext = context;
	a = &applets[BATTERY];
	tray_battery_read(a->icon, sizeof(a->icon), a->label,
	    sizeof(a->label));
	tray_battery_start(batterychanged, NULL);
	tray_keyboard_start(keyboardchanged, NULL);
	tray_playing_start(playingchanged, NULL);
	tray_sound_start(soundchanged, NULL);
	tray_radios_start(wifichanged, bluetoothchanged, NULL);
}

void
tray_applets_unwatch(void)
{
	tray_battery_stop();
	tray_keyboard_stop();
	tray_playing_stop();
	tray_sound_stop();
	tray_radios_stop();
	applets[KEYBOARD].icon[0] = '\0';
	applets[KEYBOARD].label[0] = '\0';
	notify = NULL;
}

TrayCell *
tray_cell_new(void)
{
	return calloc(1, sizeof(TrayCell));
}

void
tray_cell_free(TrayCell *cell)
{
	if (!cell)
		return;
	if (cell->color)
		CGColorRelease(cell->color);
	free(cell);
}

static int
samecell(const TrayCell *c, const char *icon, const char *label,
    double width, double height, double scale, int hovered, CGColorRef color)
{
	if (!c->drawn || strcmp(c->icon, icon) || strcmp(c->label, label))
		return 0;
	if (c->width != width || c->height != height || c->scale != scale ||
	    c->hovered != hovered)
		return 0;
	return c->color == color ||
	    (c->color && color && CGColorEqualToColor(c->color, color));
}

CGImageRef
tray_cell_draw(TrayCell *cell, const char *applet, const char *icon,
    const char *label, double width, double height, double scale,
    int hovered, CGColorRef color)
{
	Applet *a;
	CGImageRef image, art;

	if (!icon) {
		if (!(a = find(applet)))
			return NULL;
		icon = a->icon;
		label = a->label;
	}
	if (!label)
		label = "";
	if (!*icon && !*label)
		return NULL;
	if (samecell(cell, icon, label, width, height, scale, hovered, color))
		return NULL;
	art = *icon ? tray_art(icon, scale > 1, hovered) : NULL;
	if (!(image = tray_art_create_cell(width, height, scale, art, label,
	    color)))
		return NULL;
	strlcpy(cell->icon, icon, sizeof(cell->icon));
	strlcpy(cell->label, label, sizeof(cell->label));
	cell->width = width;
	cell->height = height;
	cell->scale = scale;
	cell->hovered = hovered;
	if (cell->color)
		CGColorRelease(cell->color);
	cell->color = color ? CGColorRetain(color) : NULL;
	cell->drawn = 1;
	return image;
}

const char *
tray_cell_icon(const TrayCell *cell)
{
	return *cell->icon ? cell->icon : cell->label;
}
