#ifndef MAK4_STATUS_MODEL_H
#define MAK4_STATUS_MODEL_H

#ifdef __cplusplus
extern "C" {
#endif
/* Main thread; admitted NSStatusBarWindow models only. */
int mak4_status_model_hold(void *window);
/* Both native item fields must be clear; also retires orphan backings. */
int mak4_status_model_dispose(void *item, void *window);
void mak4_status_model_awake(void *window);
void mak4_status_model_pause(void *window);
void mak4_status_model_forget(void *window);
void mak4_status_model_unhook(void);
int mak4_status_view_requires_window(void *view);
#ifdef __cplusplus
}
#endif
#endif
