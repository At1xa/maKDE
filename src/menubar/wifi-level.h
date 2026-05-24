#ifndef MAK4_WIFI_LEVEL_H
#define MAK4_WIFI_LEVEL_H

#ifdef __cplusplus
extern "C" {
#endif
/* CoreWLAN RSSI to Plasma signal quarters; nonnegative means disconnected. */
int mak4_wifi_level(long rssi);
#ifdef __cplusplus
}
#endif

#endif
