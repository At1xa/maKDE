#ifndef MAK4_PANEL_THEME_H
#define MAK4_PANEL_THEME_H

/* The Plasma theme's panel effect switches, from the plasmarc the asset build
 * copies beside the panel pieces (libplasma theme_p.cpp
 * processBlurBehindSettings, processAdaptiveTransparencySettings and
 * processContrastSettings). */
struct mak4_panel_theme {
	int blurBehind;           /* [BlurBehindEffect] enabled, default 1 */
	int adaptiveTransparency; /* [AdaptiveTransparency] enabled, default 0 */
	int contrastEnabled;      /* [ContrastEffect] enabled, default 0 */
	double contrast;          /* [ContrastEffect] contrast, default NAN */
	double intensity;         /* [ContrastEffect] intensity, default NAN */
	double saturation;        /* [ContrastEffect] saturation, default NAN */
};

/* DIR is the panel assets directory. A plasmarc without a group gives
 * Plasma's default for it; a NULL DIR or a tree without plasmarc gives the
 * default theme switches (blurBehind=1, adaptiveTransparency=1,
 * contrastEnabled=0, contrast/intensity/saturation=NAN). */
struct mak4_panel_theme mak4_panel_theme_read(const char *dir);
#endif
