#ifndef MAK4_FRAME_GATE_H
#define MAK4_FRAME_GATE_H

#ifdef __cplusplus
extern "C" {
#endif
/*
 * Stops Dock frames and new app/minimized tiles, empties and orders out its
 * strip window, clears its edge region and published geometry. 0 on success;
 * otherwise *error says why and nothing changed.
 */
int dock_frames_retire(const char **error);
/* Lets the thread run again and delivers a wake held while retired. */
void dock_frames_restore(void);
int dock_frames_retired(void);
/* Wakes held back since retirement. */
unsigned long dock_frames_held(void);
/* Minimized-window tiles refused since retirement. */
unsigned long dock_frames_refused(void);
unsigned long dock_frames_tiles(void);
unsigned long dock_frames_regions(void);
unsigned long dock_frames_rectangles(void);
#ifdef __cplusplus
}
#endif
#endif
