#ifndef MAK4_TRAY_APPLETS_H
#define MAK4_TRAY_APPLETS_H

/* Requires CoreGraphics/CoreGraphics.h. */

#ifdef __cplusplus
extern "C" {
#endif
/* Nonzero for an applet the panel draws from system state. */
int tray_applets_known(const char *applet);
/* Watch every known applet's state; changed runs on the main queue. */
void tray_applets_watch(const char *artdir, void (*changed)(void *),
    void *context);
void tray_applets_unwatch(void);
/* The applet's cell, as Plasma shows it now. */
CGImageRef tray_applets_create_image(const char *applet, double width,
    double height, double scale, int hovered, CGColorRef color)
    CF_RETURNS_RETAINED;
#ifdef __cplusplus
}
#endif
#endif
