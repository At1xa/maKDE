#ifndef MAK4_FRAME_GATE_H
#define MAK4_FRAME_GATE_H

#ifdef __cplusplus
extern "C" {
#endif
/*
 * Replaces strip frames with event and window-transition service, prevents
 * new strip tiles, and retires its window, edge region and geometry. 0 on success;
 * otherwise *error says why and nothing changed.
 */
int dock_frames_retire(const char **error);
/* Restores native production and wakes the animation thread. */
void dock_frames_restore(void);
int dock_frames_retired(void);
/* Wakes held back since retirement. */
unsigned long dock_frames_held(void);
unsigned long dock_frames_serviced(void);
/* Minimized-window tiles refused since retirement. */
unsigned long dock_frames_refused(void);
unsigned long dock_frames_tiles(void);
unsigned long dock_frames_regions(void);
unsigned long dock_frames_rectangles(void);
#ifdef __cplusplus
}
#endif
#endif
