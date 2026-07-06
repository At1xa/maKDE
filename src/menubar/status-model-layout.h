#ifndef MAK4_STATUS_MODEL_LAYOUT_H
#define MAK4_STATUS_MODEL_LAYOUT_H

/* Main thread; gates native frame computation for attached retired models. */
int mak4_status_model_layout_hook(void);
void mak4_status_model_layout_unhook(void);

#endif
