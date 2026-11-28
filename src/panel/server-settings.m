#import <AppKit/AppKit.h>
#include <math.h>
#include "../menubar/panel-geometry.h"
#include "../menubar/surface.h"
#include "server-settings.h"

int mak4_panel_settings_values(void *value, long rgb[3], long *bar, int blur_values[3]) {
	NSDictionary *cfg = (__bridge NSDictionary *)value;
	struct mak4_blur blur;
	NSColor *bg;

	if (![cfg isKindOfClass:NSDictionary.class] || mak4_surface_validate(cfg)) return 1;
	*bar = 0;
	if (mak4_surface_config(cfg).location == MAK4_PANEL_LOCATION_TOP) {
		NSScreen *first = NSScreen.screens.firstObject;
		NSMutableDictionary *docked;
		CGRect screen;
		if (!first) return 1;
		docked = [cfg mutableCopy]; docked[@"floating"] = @NO;
		screen = NSRectToCGRect(first.frame);
		*bar = lround(CGRectGetMaxY(screen) - CGRectGetMinY(mak4_surface_for(docked, screen, 0, 0).frame));
	}
	bg = mak4_surface_color(cfg[@"background"], [NSColor colorWithSRGBRed:41.0 / 255 green:46.0 / 255 blue:51.0 / 255 alpha:1]);
	rgb[0] = lround(bg.redComponent * 255); rgb[1] = lround(bg.greenComponent * 255); rgb[2] = lround(bg.blueComponent * 255);
	blur = mak4_surface_blur(cfg);
	blur_values[0] = blur.strength; blur_values[1] = blur.saturation; blur_values[2] = blur.noise;
	return 0;
}
