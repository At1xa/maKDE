#ifndef MAK4_STATUS_MODEL_NOTIFY_H
#define MAK4_STATUS_MODEL_NOTIFY_H

/* Main thread. Each node's retained child snapshot survives callbacks. */
void mak4_status_model_notify(void *view, const char *selector);

#endif
