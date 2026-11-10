#ifndef MAK4_STATUS_SCENE_H
#define MAK4_STATUS_SCENE_H

void *mak4_status_scene_windows(void);
void *mak4_status_scene_item(void *view);
int mak4_status_scene_window(void *window);
int mak4_status_scene_press(void *view, int secondary);
/* Apple menu extras are never eligible for the scene pixel transport. */
int mak4_status_scene_builtin(const char *identifier);
const char *mak4_status_scene_applet(const char *identifier);

#endif
