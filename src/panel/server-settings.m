#import <AppKit/AppKit.h>
#include <math.h>

#include "../menubar/panel-geometry.h"
#include "../menubar/surface.h"
#include "server-settings.h"

int
mak4_panel_settings_values(void *value, long rgb[3], long *bar,
    int blur_values[3])
{
	NSDictionary *config = (__bridge NSDictionary *)value;
	struct mak4_panel_config panel;
	struct mak4_blur blur;
	NSColor *fallback, *background;

	if (![config isKindOfClass:NSDictionary.class] ||
	    mak4_surface_validate(config))
		return 1;
	/*
	 * A top panel's strip: fullscreen docks it, and WindowServer reveals
	 * fullscreen companions under it.
	 */
	*bar = 0;
	panel = mak4_surface_config(config);
	if (panel.location == MAK4_PANEL_LOCATION_TOP) {
		NSScreen *first = NSScreen.screens.firstObject;
		NSMutableDictionary *docked;
		CGRect screen;
		struct mak4_surface surface;

		if (!first)
			return 1;
		docked = [config mutableCopy];
		docked[@"floating"] = @NO;
		screen = NSRectToCGRect(first.frame);
		surface = mak4_surface_for(docked, screen, 0, 0);
		*bar = lround(CGRectGetMaxY(screen) -
		    CGRectGetMinY(surface.frame));
	}
	fallback = [NSColor colorWithSRGBRed:41.0 / 255 green:46.0 / 255
	    blue:51.0 / 255 alpha:1];
	background = mak4_surface_color(config[@"background"], fallback);
	rgb[0] = lround(background.redComponent * 255);
	rgb[1] = lround(background.greenComponent * 255);
	rgb[2] = lround(background.blueComponent * 255);
	blur = mak4_surface_blur(config);
	blur_values[0] = blur.strength;
	blur_values[1] = blur.saturation;
	blur_values[2] = blur.noise;
	return 0;
}
