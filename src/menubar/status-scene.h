#ifndef MAK4_STATUS_SCENE_H
#define MAK4_STATUS_SCENE_H

void *mak4_status_scene_windows(int *unresolved);
void *mak4_status_scene_representative(void *replicas);
void mak4_status_scene_retire_window(void *window);
void mak4_status_scene_restore_window(void *window);
int mak4_status_scene_retired(void *window);
void mak4_status_agent_retire(void);
void mak4_status_agent_restore(void);
int mak4_status_agent_ready(void);
void *mak4_status_scene_item(void *view);
int mak4_status_scene_window(void *window);
int mak4_status_scene_press(void *view, int secondary);
/* Apple menu extras are never eligible for the scene pixel transport. */
int mak4_status_scene_builtin(const char *identifier);
const char *mak4_status_scene_applet(const char *identifier);

#endif
