#ifndef MAK4_CONTROL_NAME_H
#define MAK4_CONTROL_NAME_H

/* Requires CoreFoundation. Returns an owned endpoint name, or NULL. */
#ifdef __cplusplus
extern "C" {
#endif
CFStringRef mak4_control_name(const char *path, int pid);
#ifdef __cplusplus
}
#endif

#endif
