/*
 * System applets the panel draws itself from system state, as Plasma's
 * applets draw from theirs. Their owner (Control Center) only opens its
 * module on a press.
 */
#include <CoreGraphics/CoreGraphics.h>
#include <stddef.h>
#include <string.h>

#include "tray-applets.h"
#include "tray-art.h"
#include "tray-battery.h"

static void batterychanged(const char *icon, const char *label,
    void *context);

static char batteryicon[32], batterylabel[16];
static void (*notify)(void *);
static void *notifycontext;

int
tray_applets_known(const char *applet)
{
	return applet && !strcmp(applet, "battery");
}

static void
batterychanged(const char *icon, const char *label, void *context)
{
	(void)context;
	if (!strcmp(icon, batteryicon) && !strcmp(label, batterylabel))
		return;
	strlcpy(batteryicon, icon, sizeof(batteryicon));
	strlcpy(batterylabel, label, sizeof(batterylabel));
	if (notify)
		notify(notifycontext);
}

void
tray_applets_watch(const char *artdir, void (*changed)(void *),
    void *context)
{
	tray_art_root(artdir);
	notify = changed;
	notifycontext = context;
	tray_battery_read(batteryicon, sizeof(batteryicon), batterylabel,
	    sizeof(batterylabel));
	tray_battery_start(batterychanged, NULL);
}

void
tray_applets_unwatch(void)
{
	tray_battery_stop();
	notify = NULL;
}

CGImageRef
tray_applets_create_image(const char *applet, double width, double height,
    double scale, int hovered, CGColorRef color)
{
	if (!tray_applets_known(applet) || !*batteryicon)
		return NULL;
	return tray_art_create_cell(width, height, scale,
	    tray_art(batteryicon, scale > 1, hovered), batterylabel, color);
}
