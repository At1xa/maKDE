#ifndef MAK4_PANEL_THEME_H
#define MAK4_PANEL_THEME_H

/* The Plasma theme's panel effect switches, from the plasmarc the asset build
 * copies beside the panel pieces (libplasma theme_p.cpp
 * processBlurBehindSettings and processAdaptiveTransparencySettings). */
struct mak4_panel_theme {
	int blurBehind;		/* [BlurBehindEffect] enabled, default 1 */
	int adaptiveTransparency; /* [AdaptiveTransparency] enabled, default 0 */
};

#ifdef __cplusplus
extern "C" {
#endif
/* DIR is the panel assets directory. A plasmarc without a group gives
 * Plasma's default for it; a NULL DIR or a tree without plasmarc gives the
 * shipped Oxygen switches, which enable both. */
struct mak4_panel_theme mak4_panel_theme_read(const char *dir);
#ifdef __cplusplus
}
#endif
#endif
