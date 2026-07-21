#ifndef MAK4_TRAY_SOUND_H
#define MAK4_TRAY_SOUND_H

typedef void (*TraySoundChanged)(const char *icon, void *context);

#ifdef __cplusplus
extern "C" {
#endif
/* plasma-pa's icon for an output at volume (0 to 1). */
const char *tray_sound_icon(int muted, double volume);
/* Reports now and after every icon change, on the main queue. */
void tray_sound_start(TraySoundChanged changed, void *context);
void tray_sound_stop(void);
#ifdef __cplusplus
}
#endif
#endif
