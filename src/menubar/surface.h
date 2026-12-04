#ifndef MAK4_SURFACE_H
#define MAK4_SURFACE_H

#include "panel-blur.h"

/*
 * Requires CoreGraphics, objc/runtime.h and panel-geometry.h.
 *
 * bar.json settings shared by the menu and status surfaces: Plasma 6 panel
 * options and the resulting geometry. Every owner computes the same panel from
 * the same file. config is the parsed JSON dictionary.
 */

/* One display's panel in Cocoa screen coordinates. */
struct mak4_surface {
	CGRect window;		/* the panel window, floating gaps included */
	CGRect frame;		/* the panel background */
	CGRect content;		/* where applets (menus, status items) go */
	unsigned borders;	/* MAK4_PANEL_* border */
	CGFloat thickness;
	struct mak4_panel_geometry geometry; /* Plasma's window coordinates */
};

/* KWin's Effect-blur and Background Contrast settings (kwinrc/plasmarc). */
struct mak4_blur {
	int strength, saturation, noise;
	struct mak4_contrast contrast;
};

/* JSON reads are autoreleased; options are NSJSONReadingOptions. */
id mak4_surface_read(id path, unsigned long options);
/* MAK4_MENU_CONFIG or root/config/panel.json. */
id mak4_surface_configuration(id root, unsigned long options);
/* NULL, or why the configuration is invalid (a static string). */
const char *mak4_surface_validate(id config);
/* Owner configuration also requires readable artwork and an integrated panel.
 * menu enables the Global Menu font check and diagnostics. */
const char *mak4_surface_validate_owner(id config, int menu);
struct mak4_panel_config mak4_surface_config(id config);
/* fixed: the side prefix's KSvg fixed margins. Content length is not shared
 * between owners yet, so fit and custom panels take their longest length. */
struct mak4_surface mak4_surface_layout(id config, CGRect screen,
    struct mak4_panel_insets fixed);
struct mak4_blur mak4_surface_blur(id config);
/* The KSvg fixed margins of the configured panel assets, zero without
 * them. */
struct mak4_panel_insets mak4_surface_margins(id config);
/* A display's panel as an owner shows it: an integrated floating panel
 * takes floatingness, or none on a fullscreen Space. */
struct mak4_surface mak4_surface_for(id config, CGRect screen, int fullscreen,
    double floatingness);
/* An [r,g,b] array of finite sRGB components in [0,1] as an autoreleased
 * NSColor, otherwise fallback. */
id mak4_surface_color(id values, id fallback);

#endif
