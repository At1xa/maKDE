#ifndef MAK4_BATTERY_ICON_H
#define MAK4_BATTERY_ICON_H

/* Requires stddef.h. */

#ifdef __cplusplus
extern "C" {
#endif
/* The battery icon name Plasma shows (see battery-icon.c) into name. */
void battery_icon(int present, int percent, int plugged, char *name,
    size_t size);
#ifdef __cplusplus
}
#endif
#endif
