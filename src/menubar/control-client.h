#ifndef MAK4_CONTROL_CLIENT_H
#define MAK4_CONTROL_CLIENT_H

/* Requires CoreFoundation/CoreFoundation.h. */
#ifdef __cplusplus
extern "C" {
#endif
/* 0: no endpoint; 1: delivered; negative: delivery error, never replay. */
int mak4_control_send(const char *endpoint, const char *command,
    const char *argument, CFDataRef *reply);
int mak4_control_send_image(const char *path, int pid, const char *command,
    const char *argument, CFDataRef *reply);
#ifdef __cplusplus
}
#endif

#endif
