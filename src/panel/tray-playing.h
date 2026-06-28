#ifndef MAK4_TRAY_PLAYING_H
#define MAK4_TRAY_PLAYING_H

typedef void (*TrayPlayingChanged)(const char *icon, void *context);

#ifdef __cplusplus
extern "C" {
#endif
/* The media applet's icon while media is playing or paused. */
const char *tray_playing_icon(int playing);
/* Reports now and after every icon change, on the main queue. */
void tray_playing_start(TrayPlayingChanged changed, void *context);
void tray_playing_stop(void);
#ifdef __cplusplus
}
#endif
#endif
