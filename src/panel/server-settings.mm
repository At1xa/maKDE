#include "../menubar/surface-config.hpp"
#include "server-settings.h"

/* Bridge to the existing shared geometry until that module moves to C. */
int
mak4_panel_settings_values(void *value, int need_reserve, long *reserve,
    long rgb[3], int blur_values[3])
{
	NSDictionary *config = (__bridge NSDictionary *)value;
	if (![config isKindOfClass:NSDictionary.class] ||
	    !menuSurface::validate(config).empty())
		return 1;
	if (need_reserve) {
		if (!NSScreen.screens.count)
			return 1;
		*reserve = 0;
		if (menuSurface::panelConfig(config).location ==
		    kdePanel::Location::Top) {
			NSRect screen = NSScreen.screens[0].frame;
			NSMutableDictionary *attached = [config mutableCopy];
			attached[@"floating"] = @NO;
			auto panel = menuSurface::surface(attached, screen);
			*reserve = lround(NSMaxY(screen) - NSMinY(panel.frame));
		}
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
