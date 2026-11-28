#ifndef MAK4_FRAME_GATE_H
#define MAK4_FRAME_GATE_H
int dock_frames_retire(const char **error);
void dock_frames_restore(void);
int dock_frames_retired(void);
unsigned long dock_frames_held(void);
unsigned long dock_frames_serviced(void);
unsigned long dock_frames_refused(void);
unsigned long dock_frames_tiles(void);
unsigned long dock_frames_regions(void);
unsigned long dock_frames_rectangles(void);
#endif
