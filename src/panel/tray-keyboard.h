#ifndef MAK4_TRAY_KEYBOARD_H
#define MAK4_TRAY_KEYBOARD_H

/* Requires stddef.h. */

typedef void (*TrayKeyboardChanged)(const char *icon, const char *label,
    void *context);

#ifdef __cplusplus
extern "C" {
#endif
/*
 * The keyboard applet for the current input source: its first language's
 * code as the label, or the input-keyboard icon without one.
 */
void tray_keyboard_read(char *icon, size_t iconsize, char *label,
    size_t labelsize);
/* Reports now and after every input source change, on the main queue. */
void tray_keyboard_start(TrayKeyboardChanged changed, void *context);
void tray_keyboard_stop(void);
#ifdef __cplusplus
}
#endif
#endif
