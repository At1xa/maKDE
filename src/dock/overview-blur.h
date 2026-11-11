#ifndef MAK4_DOCK_OVERVIEW_BLUR_H
#define MAK4_DOCK_OVERVIEW_BLUR_H

#ifdef __cplusplus
extern "C" {
#endif

/* Run in the wallpaper owner (WindowManager on macOS 27). Match CALayerHost
 * layers named com.apple.wallpaper; restore their native filters on exit.
 * The owner supplies Mission Control transitions on its main queue. */
int mak4_overview_blur_install(double r, double g, double b);
void mak4_overview_blur_remove(void);
void mak4_overview_blur_set_active(int active);
int mak4_overview_blur_hooked(void);

#ifdef __cplusplus
}
#endif

#endif
