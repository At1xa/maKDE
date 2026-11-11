#ifndef MAK4_TRAY_APPLETS_H
#define MAK4_TRAY_APPLETS_H

/* Requires CoreGraphics/CoreGraphics.h. */

/* A slot's last drawn cell. */
typedef struct TrayCell TrayCell;

#ifdef __cplusplus
extern "C" {
#endif
/* Nonzero for an applet the panel draws from system state. */
int tray_applets_known(const char *applet);
/* Nonzero when an applet currently has state to show. */
int tray_applets_active(const char *applet);
/* Watch every known applet's state; changed runs on the main queue. */
void tray_applets_watch(const char *artdir, void (*changed)(void *),
    void *context);
void tray_applets_unwatch(void);
TrayCell *tray_cell_new(void);
void tray_cell_free(TrayCell *cell);
/*
 * The cell for icon and label as Plasma shows it, from the owner's state, or
 * with icon NULL from the applet's own. NULL when nothing would change since
 * the cell was last drawn, or before the applet has state.
 */
CGImageRef tray_cell_draw(TrayCell *cell, const char *applet,
    const char *icon, const char *label, double width, double height,
    double scale, int hovered, CGColorRef color) CF_RETURNS_RETAINED;
/* The icon last drawn, or its label without one; "" before the first. */
const char *tray_cell_icon(const TrayCell *cell);
#ifdef __cplusplus
}
#endif
#endif
