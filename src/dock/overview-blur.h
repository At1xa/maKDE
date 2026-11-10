#ifndef MAK4_DOCK_OVERVIEW_BLUR_H
#define MAK4_DOCK_OVERVIEW_BLUR_H

#ifdef __cplusplus
extern "C" {
#endif

/* Apply KDE's overview blur and theme underlay to Dock CAContext roots
 * that host remote layers. */
int mak4_overview_blur_install(double r, double g, double b);
void mak4_overview_blur_remove(void);
void mak4_overview_blur_set_active(int active);
int mak4_overview_blur_hooked(void);

#ifdef __cplusplus
}
#endif

#endif
