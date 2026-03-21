#ifndef MAK4_DOCK_OVERVIEW_BLUR_H
#define MAK4_DOCK_OVERVIEW_BLUR_H

#ifdef __cplusplus
extern "C" {
#endif

/* Hooks -[_TtC4Dock22DesktopWallpaperWindow setBlurredForExpose:] inside Dock
 * to apply KDE's overview model (kwin/src/plugins/overview/Main.qml:296-322):
 * FastBlur (radius: 64 -> 32 pt at 2x) on wallpaperLayerContainer.layer plus a
 * 0.7 opacity underlay in the active theme's background color (r, g, b). */
int mak4_overview_blur_install(double r, double g, double b);
void mak4_overview_blur_remove(void);
void mak4_overview_blur_set_active(int active);
int mak4_overview_blur_hooked(void);

#ifdef __cplusplus
}
#endif

#endif
