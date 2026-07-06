#ifndef MAK4_STATUS_MODEL_H
#define MAK4_STATUS_MODEL_H

#ifdef __cplusplus
extern "C" {
#endif
/* Main thread; admitted NSStatusBarWindow models only. */
int mak4_status_model_hold(void *window);
/* Allocates a paused unbacked NSStatusBarWindow (windowNumber == -1). */
void *mak4_status_model_create(void *item);
/* Both native item fields must be clear; also retires orphan backings. */
int mak4_status_model_dispose(void *item, void *window);
void mak4_status_model_awake(void *window);
void mak4_status_model_pause(void *window);
void mak4_status_model_forget(void *window);
void mak4_status_model_unhook(void);
int mak4_status_model_context(void *window);
int mak4_status_model_attach(void *window, void *view);
void mak4_status_model_detach(void *window);
void mak4_status_model_place(void *window, double x, double y,
    double width, double height);
int mak4_status_model_input(void *view, double *x, double *y);
void mak4_status_model_show(void *view, int shown);
void *mak4_status_model_hit(void *view, double x, double y);
void mak4_status_model_align(void *view, double x, double y);
int mak4_status_view_requires_window(void *view);
#ifdef __cplusplus
}
#endif
#endif
