#ifndef MAK4_TRAY_KEYBOARD_H
#define MAK4_TRAY_KEYBOARD_H

/* Requires stddef.h. */

typedef void (*TrayKeyboardChanged)(const char *icon, const char *label,
    void *context);

#ifdef __cplusplus
extern "C" {
#endif
/* Number of enabled, selectable keyboard input sources. */
size_t tray_keyboard_count(void);
/*
 * Format the keyboard applet for sources enabled keyboard input sources and
 * the current source's language tag. Empty icon and label when sources <= 1.
 */
void tray_keyboard_format(size_t sources, const char *language, char *icon,
    size_t iconsize, char *label, size_t labelsize);
/*
 * The keyboard applet for the current input source: its first language's
 * code as the label, or the input-keyboard icon without one; empty when
 * at most one keyboard input source is enabled.
 */
void tray_keyboard_read(char *icon, size_t iconsize, char *label,
    size_t labelsize);
/*
 * Reports now and after every selected or enabled input source change, on
 * the main queue.
 */
void tray_keyboard_start(TrayKeyboardChanged changed, void *context);
void tray_keyboard_stop(void);
#ifdef __cplusplus
}
#endif
#endif
