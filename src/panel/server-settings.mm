#include "../menubar/surface-config.hpp"
#include "server-settings.h"

/* Bridge to the shared panel configuration until that module moves to C. */
int
mak4_panel_settings_values(void *value, long rgb[3], long *bar,
    int blur_values[3])
{
	NSDictionary *config = (__bridge NSDictionary *)value;
	if (![config isKindOfClass:NSDictionary.class] ||
	    !menuSurface::validate(config).empty())
		return 1;
	/*
	 * A top panel's strip: fullscreen docks it, and WindowServer reveals
	 * fullscreen companions under it.
	 */
	*bar = 0;
	if (menuSurface::panelConfig(config).location ==
	    MAK4_PANEL_LOCATION_TOP) {
		NSScreen *first = NSScreen.screens.firstObject;
		NSMutableDictionary *docked = [config mutableCopy];
		NSRect screen;

		if (!first)
			return 1;
		screen = first.frame;
		docked[@"floating"] = @NO;
		*bar = lround(NSMaxY(screen) -
		    NSMinY(menuSurface::surface(docked, screen).frame));
	}
	NSColor *background = menuSurface::background(config);
	rgb[0] = lround(background.redComponent * 255);
	rgb[1] = lround(background.greenComponent * 255);
	rgb[2] = lround(background.blueComponent * 255);
	auto blur = menuSurface::blurSettings(config);
	blur_values[0] = blur.strength;
	blur_values[1] = blur.saturation;
	blur_values[2] = blur.noise;
	return 0;
}
