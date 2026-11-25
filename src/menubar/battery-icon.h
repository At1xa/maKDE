#ifndef MAK4_BATTERY_ICON_H
#define MAK4_BATTERY_ICON_H

/* Requires stddef.h. */

/* The battery icon name Plasma shows (see battery-icon.c) into name. */
void battery_icon(int present, int percent, int plugged, char *name,
    size_t size);
#endif
