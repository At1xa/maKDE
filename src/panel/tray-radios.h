#ifndef MAK4_TRAY_RADIOS_H
#define MAK4_TRAY_RADIOS_H

typedef void (*TrayRadioChanged)(const char *icon, void *context);

void tray_radios_start(TrayRadioChanged wifi, TrayRadioChanged bluetooth,
    void *context);
void tray_radios_stop(void);

#endif
