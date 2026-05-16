#ifndef MAK4_MENU_CONTROL_H
#define MAK4_MENU_CONTROL_H

/*
 * Requires CoreFoundation.
 *
 * Commands reach an already loaded runtime on its main loop, without another
 * injected worker, through a local message port named after the runtime's
 * image (org.mak4.menu.STEM.PID). Menu input and drawing remain entirely
 * inside the owner. A request is "COMMAND\0ARGUMENT\0"; call's reply must
 * outlive the call (command-reply.h).
 */
#ifdef __cplusplus
extern "C" {
#endif

/* The listening port, owned, or NULL when the owner forbids one. */
CFMessagePortRef mak4_menu_control_listen(const void *image,
    const char *(*call)(const char *command, const char *argument));

#ifdef __cplusplus
}
#endif
#endif
