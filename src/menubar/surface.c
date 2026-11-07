#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <string.h>

#include "../objc.h"
#include "panel-geometry.h"
#include "panel-image.h"
#include "panel-theme.h"
#include "surface.h"

#define LEN(a) (sizeof(a) / sizeof(*(a)))

static id
get(id config, const char *key)
{
	return config ? MSG1(id, config, "objectForKey:", id, STR(key)) : 0;
}

static int
kind(id object, const char *name)
{
	return object && MSG1(BOOL, object, "isKindOfClass:", id, CLS(name));
}

static double
number(id value)
{
	return value ? MSG(double, value, "doubleValue") : 0;
}

static int
flag(id value)
{
	return value && MSG(BOOL, value, "boolValue");
}

static int
is(id value, const char *text)
{
	return kind(value, "NSString") && !strcmp(MSG(const char *, value,
	    "UTF8String"), text);
}

static int
choice(id config, const char *key, const char *const *values, size_t n)
{
	id v = get(config, key);
	size_t i;

	if (!v)
		return 1;
	for (i = 0; i < n; i++)
		if (is(v, values[i]))
			return 1;
	return 0;
}

const char *
mak4_surface_validate(id config)
{
	static const char *const numbers[] = {"thickness", "offset",
	    "minLength", "maxLength", "fontSize", "blurStrength", "saturation",
	    "noiseStrength"};
	static const char *const numbererrors[] = {
	    "ERROR: invalid panel thickness.\n", "ERROR: invalid panel offset.\n",
	    "ERROR: invalid panel minLength.\n",
	    "ERROR: invalid panel maxLength.\n",
	    "ERROR: invalid panel fontSize.\n",
	    "ERROR: invalid panel blurStrength.\n",
	    "ERROR: invalid panel saturation.\n",
	    "ERROR: invalid panel noiseStrength.\n"};
	static const char *const locations[] = {"top", "bottom"};
	static const char *const modes[] = {"adaptive", "opaque", "translucent"};
	static const char *const lengths[] = {"fill", "fit", "custom"};
	static const char *const aligns[] = {"left", "center", "right"};
	static const char *const flags[] = {"floating", "customViews",
	    "windowlessButtons", "shadow", "clock", "integrated",
	    "fullscreenReveal"};
	static const char *const flagerrors[] = {
	    "ERROR: floating must be a boolean.\n",
	    "ERROR: customViews must be a boolean.\n",
	    "ERROR: windowlessButtons must be a boolean.\n",
	    "ERROR: shadow must be a boolean.\n",
	    "ERROR: clock must be a boolean.\n",
	    "ERROR: integrated must be a boolean.\n",
	    "ERROR: fullscreenReveal must be a boolean.\n"};
	static const char *const replaced[] = {"edge", "height", "x", "y",
	    "width", "panelStyle"};
	static const char *const replacederrors[] = {
	    "ERROR: edge was replaced by Plasma's panel options (location, "
	    "thickness, lengthMode, alignment, offset, minLength, maxLength, "
	    "floating).\n",
	    "ERROR: height was replaced by Plasma's panel options (location, "
	    "thickness, lengthMode, alignment, offset, minLength, maxLength, "
	    "floating).\n",
	    "ERROR: x was replaced by Plasma's panel options (location, "
	    "thickness, lengthMode, alignment, offset, minLength, maxLength, "
	    "floating).\n",
	    "ERROR: y was replaced by Plasma's panel options (location, "
	    "thickness, lengthMode, alignment, offset, minLength, maxLength, "
	    "floating).\n",
	    "ERROR: width was replaced by Plasma's panel options (location, "
	    "thickness, lengthMode, alignment, offset, minLength, maxLength, "
	    "floating).\n",
	    "ERROR: panelStyle was replaced by Plasma's panel options (location, "
	    "thickness, lengthMode, alignment, offset, minLength, maxLength, "
	    "floating).\n"};
	id v, yes = (id)kCFBooleanTrue, no = (id)kCFBooleanFalse;
	size_t i;

	v = get(config, "taskAssets");
	if (v && (!kind(v, "NSString") || !MSG(unsigned long, v, "length")))
		return "ERROR: invalid taskAssets.\n";
	for (i = 0; i < LEN(numbers); i++) {
		v = get(config, numbers[i]);
		if (v && (!kind(v, "NSNumber") || !isfinite(number(v)) ||
		    number(v) < 0))
			return numbererrors[i];
	}
	if (!choice(config, "location", locations, LEN(locations)))
		return "ERROR: invalid location.\n";
	if (!choice(config, "opacityMode", modes, LEN(modes)))
		return "ERROR: invalid opacityMode.\n";
	/* panelCovered pins the covered state (Panel.qml:191) so the opaque
	 * appearance can be looked at without a window to cover the panel. */
	if ((v = get(config, "floating")) && !kind(v, "NSNumber"))
		return "ERROR: invalid floating.\n";
	if ((v = get(config, "panelCovered")) && !kind(v, "NSNumber"))
		return "ERROR: invalid panelCovered.\n";
	if (!choice(config, "lengthMode", lengths, LEN(lengths)))
		return "ERROR: invalid lengthMode.\n";
	if (!choice(config, "alignment", aligns, LEN(aligns)))
		return "ERROR: invalid alignment.\n";
	if ((v = get(config, "blurStrength")) && number(v) > 15)
		return "ERROR: blurStrength is KWin's 0 (off) to 15.\n";
	if ((v = get(config, "saturation")) && (number(v) < 100 ||
	    number(v) > 500))
		return "ERROR: saturation is KWin's blur Saturation, 100 to 500.\n";
	if ((v = get(config, "noiseStrength")) && number(v) > 14)
		return "ERROR: noiseStrength is KWin's blur NoiseStrength, 0 to "
		    "14.\n";
	if (get(config, "contrast"))
		return "ERROR: contrast was KWin's backgroundcontrast effect, which "
		    "Plasma 6.8 no longer has; the blur's saturation replaces "
		    "it.\n";
	for (i = 0; i < LEN(flags); i++) {
		v = get(config, flags[i]);
		if (v && v != yes && v != no)
			return flagerrors[i];
	}
	for (i = 0; i < LEN(replaced); i++)
		if (get(config, replaced[i]))
			return replacederrors[i];
	return NULL;
}

struct mak4_blur
mak4_surface_blur(id config)
{
	struct mak4_blur blur = {15, 150, 5};
	id v, assets;

	if ((v = get(config, "blurStrength")))
		blur.strength = (int)lround(number(v));
	if ((v = get(config, "saturation")))
		blur.saturation = (int)lround(number(v));
	if ((v = get(config, "noiseStrength")))
		blur.noise = (int)lround(number(v));
	/* A Plasma theme can turn KWin's blur behind its panel off. */
	assets = get(config, "panelAssets");
	if (!kind(assets, "NSString"))
		assets = 0;
	if (!mak4_panel_theme_read(assets ? MSG(const char *, assets,
	    "fileSystemRepresentation") : NULL).blurBehind)
		blur.strength = 0;
	return blur;
}

struct mak4_panel_config
mak4_surface_config(id config)
{
	struct mak4_panel_config c = mak4_panel_default_config;
	id length = get(config, "lengthMode"), align = get(config, "alignment");
	id v;

	c.location = is(get(config, "location"), "bottom") ?
	    MAK4_PANEL_LOCATION_BOTTOM : MAK4_PANEL_LOCATION_TOP;
	if ((v = get(config, "thickness")))
		c.thickness = (int)lround(number(v));
	c.length = is(length, "fit") ? MAK4_PANEL_FIT : is(length, "custom") ?
	    MAK4_PANEL_CUSTOM : MAK4_PANEL_FILL;
	c.align = is(align, "left") ? MAK4_PANEL_ALIGN_LEFT :
	    is(align, "right") ? MAK4_PANEL_ALIGN_RIGHT : MAK4_PANEL_ALIGN_CENTER;
	c.offset = (int)lround(number(get(config, "offset")));
	c.minLength = (int)lround(number(get(config, "minLength")));
	c.maxLength = (int)lround(number(get(config, "maxLength")));
	c.floating = flag(get(config, "floating"));
	if ((v = get(config, "floatingness")))
		c.floatingness = number(v);
	return c;
}

struct mak4_surface
mak4_surface_layout(id config, CGRect screen, struct mak4_panel_insets fixed)
{
	struct mak4_panel_rect display = {(int)lround(CGRectGetMinX(screen)), 0,
	    (int)lround(screen.size.width), (int)lround(screen.size.height)};
	struct mak4_panel_geometry g;
	struct mak4_surface s;
	CGRect w;

	g = mak4_panel_layout(mak4_surface_config(config), display, display.w,
	    fixed, 0);
	/* Qt's y grows down from the screen's top edge; Cocoa's up from its
	 * bottom. */
	w = CGRectMake(g.window.x, CGRectGetMaxY(screen) - g.window.y -
	    g.window.h, g.window.w, g.window.h);
	s.window = w;
	s.frame = CGRectMake(CGRectGetMinX(w) + g.frame.x, CGRectGetMaxY(w) -
	    g.frame.y - g.frame.h, g.frame.w, g.frame.h);
	s.content = CGRectMake(CGRectGetMinX(w) + g.content.left,
	    CGRectGetMinY(w) + g.content.bottom,
	    w.size.width - g.content.left - g.content.right,
	    w.size.height - g.content.top - g.content.bottom);
	s.borders = g.borders;
	s.thickness = g.frame.h;
	s.geometry = g;
	return s;
}

id
mak4_surface_color(id values, id fallback)
{
	double c[3];
	unsigned long i;
	id value;

	if (!kind(values, "NSArray") || MSG(unsigned long, values, "count") != 3)
		return fallback;
	for (i = 0; i < 3; i++) {
		value = MSG1(id, values, "objectAtIndex:", unsigned long, i);
		if (!kind(value, "NSNumber"))
			return fallback;
		c[i] = number(value);
		if (!isfinite(c[i]) || c[i] < 0 || c[i] > 1)
			return fallback;
	}
	return MSG4(id, CLS("NSColor"), "colorWithSRGBRed:green:blue:alpha:",
	    CGFloat, c[0], CGFloat, c[1], CGFloat, c[2], CGFloat, 1);
}

struct mak4_panel_insets
mak4_surface_margins(id config)
{
	struct mak4_panel_insets insets = {0, 0, 0, 0};
	id assets = get(config, "panelAssets");
	double m[4] = {0, 0, 0, 0};

	if (!kind(assets, "NSString"))
		return insets;
	mak4_panel_margins(MSG(const char *, assets, "UTF8String"),
	    is(get(config, "location"), "bottom") ? "bottom" : "top", m);
	insets.left = (int)lround(m[0]);
	insets.top = (int)lround(m[1]);
	insets.right = (int)lround(m[2]);
	insets.bottom = (int)lround(m[3]);
	return insets;
}

struct mak4_surface
mak4_surface_for(id config, CGRect screen, int fullscreen, double floatingness)
{
	id resolved = config;

	if (flag(get(config, "integrated")) && flag(get(config, "floating"))) {
		resolved = MSG(id, MSG(id, config, "mutableCopy"), "autorelease");
		MSG2(void, resolved, "setObject:forKey:", id, MSG1(id,
		    CLS("NSNumber"), "numberWithDouble:", double, fullscreen ? 0 :
		    floatingness), id, STR("floatingness"));
	}
	return mak4_surface_layout(resolved, screen, mak4_surface_margins(config));
}
