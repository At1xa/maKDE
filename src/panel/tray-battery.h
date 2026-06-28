#ifndef MAK4_TRAY_BATTERY_H
#define MAK4_TRAY_BATTERY_H

/* Requires stddef.h. */

typedef void (*TrayBatteryChanged)(const char *icon, const char *label,
    void *context);

#ifdef __cplusplus
extern "C" {
#endif
/* The internal battery's icon name and label ("" unless shown). */
void tray_battery_read(char *icon, size_t iconsize, char *label,
    size_t labelsize);
/* Reports now and after every change, on the main queue. */
int tray_battery_start(TrayBatteryChanged changed, void *context);
void tray_battery_stop(void);
#ifdef __cplusplus
}
#endif
#endif
