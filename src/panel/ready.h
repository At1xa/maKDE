#ifndef MAK4_PANEL_READY_H
#define MAK4_PANEL_READY_H

#ifdef __cplusplus
extern "C" {
#endif
void mak4_panel_serving(void);
void mak4_panel_serving_schedule(void);
void mak4_panel_ready(void);
void mak4_panel_ready_dock(int pending);
void mak4_panel_ready_hold(void);
void mak4_panel_ready_release(void);
#ifdef __cplusplus
}
#endif

#endif
