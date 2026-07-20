/*
 * Plasma 6.8.2 BatteryIcon.qml fillElement: the charge level in tens, rounded
 * at the fives, with "-charging" whenever plugged in, full or not. The
 * fully-charged case differs only with a power profile icon, which macOS has
 * none of.
 */
#include <stddef.h>
#include <stdio.h>

#include "battery-icon.h"

void
battery_icon(int present, int percent, int plugged, char *name, size_t size)
{
	int level;

	if (!present) {
		snprintf(name, size, "battery-missing");
		return;
	}
	if (percent >= 95)
		level = 100;
	else if (percent > 5)
		level = (percent + 5) / 10 * 10;
	else
		level = 0;
	snprintf(name, size, "battery-%03d%s", level,
	    plugged ? "-charging" : "");
}
