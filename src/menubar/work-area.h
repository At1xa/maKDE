#ifndef MAK4_WORK_AREA_H
#define MAK4_WORK_AREA_H

/*
 * Work area under the replacement panel, inside each injected application.
 * Plasma reserves a normal panel's thickness() and nothing for its floating
 * gaps (plasma-workspace shell/panelview.cpp:1543-1571, updateExclusiveZone):
 * a window that reaches a floating panel makes it attach instead. AppKit takes
 * the work area from -[NSScreen visibleFrame] for zoom, new-window placement
 * and keeping title bars reachable, so that frame leaves the panel's strip
 * free. Full-screen windows use the screen frame and still cover the panel,
 * like the native menu bar.
 */
#ifdef __cplusplus
extern "C" {
#endif

/* height > 0 installs the hook (or changes the reservation); 0 restores
 * AppKit's own. Main thread only. */
void mak4_work_area_reserve(double height);
/* Points kept from the top of every screen; 0 when unchanged. */
double mak4_work_area_reserved(void);

/* Native notification top padding reads both the revealed menu height and
 * system status-bar thickness on 26B131. Supply the panel's top reservation
 * to the uniquely matched padding calculation, including zero for a bottom
 * panel. Other callers keep AppKit's values. The status runtime owns these
 * hooks; the title runtime owns visibleFrame. Main thread only. */
int mak4_work_area_notifications(double top);
void mak4_work_area_notifications_restore(void);

#ifdef __cplusplus
}
#endif
#endif
