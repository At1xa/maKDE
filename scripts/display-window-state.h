#ifndef MAK4_DISPLAY_WINDOW_STATE_H
#define MAK4_DISPLAY_WINDOW_STATE_H

struct display_windows;
struct display_windows *display_windows_save(void);
int display_windows_restore(struct display_windows *windows);
void display_windows_free(struct display_windows *windows);

#endif
