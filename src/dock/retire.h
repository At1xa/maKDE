/* Requires objc/objc.h. */
id dock_bar_retain(void);
int dock_frames_retire(const char **error);
void dock_frames_restore(void);
int dock_frames_retired(void);
unsigned long dock_frames_held(void);
unsigned long dock_frames_serviced(void);
unsigned long dock_frames_tiles(void);
unsigned long dock_frames_regions(void);
unsigned long dock_frames_rectangles(void);
