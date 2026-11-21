#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdlib.h>
#include <string.h>

#include "../objc.h"
#include "panel-geometry.h"
#include "panel-image.h"
#include "panel-theme.h"
#include "surface.h"

#define LEN(a) (sizeof(a) / sizeof(*(a)))
#define NUMBER(name) {CFSTR(#name), "ERROR: invalid panel " #name ".\n"}
#define FLAG(name) {CFSTR(#name), "ERROR: " #name " must be a boolean.\n"}
#define REPLACED(name) {CFSTR(#name), "ERROR: " #name \
    " was replaced by Plasma's panel options (location, thickness, " \
    "lengthMode, alignment, offset, minLength, maxLength, floating).\n"}

id
mak4_surface_read(id path, unsigned long options)
{
	id data = MSG1(id, CLS("NSData"), "dataWithContentsOfFile:", id, path);

	return data ? MSG3(id, CLS("NSJSONSerialization"),
	    "JSONObjectWithData:options:error:", id, data, unsigned long, options,
	    id *, NULL) : 0;
}

id
mak4_surface_configuration(id root, unsigned long options)
{
	const char *value = getenv("MAK4_MENU_CONFIG");
	id path = STR(value ? value : "config/panel.json");

	if (!path || !root)
		return 0;
	if (!MSG(BOOL, path, "isAbsolutePath"))
		path = MSG1(id, root, "stringByAppendingPathComponent:", id, path);
	return mak4_surface_read(path, options);
}


static int
is(id value, const char *text)
{
	return mak4_kind(value, "NSString") && !strcmp(MSG(const char *, value,
	    "UTF8String"), text);
}

static int
choice(id config, CFStringRef key, const char *const *values, size_t n)
{
	id v = mak4_get_key(config, key);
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
	static const struct field {
		CFStringRef key;
		const char *error;
	} numbers[] = {
	    NUMBER(thickness), NUMBER(offset), NUMBER(minLength),
	    NUMBER(maxLength), NUMBER(fontSize), NUMBER(blurStrength),
	    NUMBER(saturation), NUMBER(noiseStrength)
	};
	static const char *const locations[] = {"top", "bottom"};
	static const char *const modes[] = {"adaptive", "opaque", "translucent"};
	static const char *const lengths[] = {"fill", "fit", "custom"};
	static const char *const aligns[] = {"left", "center", "right"};
	static const struct field flags[] = {
	    FLAG(floating), FLAG(customViews), FLAG(windowlessButtons),
	    FLAG(shadow), FLAG(clock), FLAG(integrated), FLAG(fullscreenReveal)
	};
	static const struct field replaced[] = {
	    REPLACED(edge), REPLACED(height), REPLACED(x), REPLACED(y),
	    REPLACED(width), REPLACED(panelStyle)
	};
	id v, yes = (id)kCFBooleanTrue, no = (id)kCFBooleanFalse;
	size_t i;

	v = mak4_get(config, "taskAssets");
	if (v && (!mak4_kind(v, "NSString") || !MSG(unsigned long, v, "length")))
		return "ERROR: invalid taskAssets.\n";
	for (i = 0; i < LEN(numbers); i++) {
		v = mak4_get_key(config, numbers[i].key);
		if (v && (!mak4_kind(v, "NSNumber") || !isfinite(mak4_double(v)) ||
		    mak4_double(v) < 0))
			return numbers[i].error;
	}
	if (!choice(config, CFSTR("location"), locations, LEN(locations)))
		return "ERROR: invalid location.\n";
	if (!choice(config, CFSTR("opacityMode"), modes, LEN(modes)))
		return "ERROR: invalid opacityMode.\n";
	/* panelCovered pins the covered state (Panel.qml:191) so the opaque
	 * appearance can be looked at without a window to cover the panel. */
	if ((v = mak4_get(config, "floating")) && !mak4_kind(v, "NSNumber"))
		return "ERROR: invalid floating.\n";
	if ((v = mak4_get(config, "panelCovered")) && !mak4_kind(v, "NSNumber"))
		return "ERROR: invalid panelCovered.\n";
	if (!choice(config, CFSTR("lengthMode"), lengths, LEN(lengths)))
		return "ERROR: invalid lengthMode.\n";
	if (!choice(config, CFSTR("alignment"), aligns, LEN(aligns)))
		return "ERROR: invalid alignment.\n";
	if ((v = mak4_get(config, "blurStrength")) && mak4_double(v) > 15)
		return "ERROR: blurStrength is KWin's 0 (off) to 15.\n";
	if ((v = mak4_get(config, "saturation")) && (mak4_double(v) < 100 ||
	    mak4_double(v) > 500))
		return "ERROR: saturation is KWin's blur Saturation, 100 to 500.\n";
	if ((v = mak4_get(config, "noiseStrength")) && mak4_double(v) > 14)
		return "ERROR: noiseStrength is KWin's blur NoiseStrength, 0 to "
		    "14.\n";
	if (mak4_get(config, "contrast"))
		return "ERROR: contrast was KWin's backgroundcontrast effect, which "
		    "Plasma 6.8 no longer has; the blur's saturation replaces "
		    "it.\n";
	for (i = 0; i < LEN(flags); i++) {
		v = mak4_get_key(config, flags[i].key);
		if (v && v != yes && v != no)
			return flags[i].error;
	}
	for (i = 0; i < LEN(replaced); i++)
		if (mak4_get_key(config, replaced[i].key))
			return replaced[i].error;
	if ((v = mak4_get(config, "panelAssets")) &&
	    (!mak4_kind(v, "NSString") || !mak4_length(v)))
		return "ERROR: invalid panelAssets.\n";
	if ((v = mak4_get(config, "backgroundOwner")) &&
	    (!mak4_kind(v, "NSString") || !mak4_length(v)))
		return "ERROR: invalid backgroundOwner.\n";
	return NULL;
}

const char *
mak4_surface_validate_owner(id config, int menu)
{
	const char *error;
	id assets, font;
	double margins[4];

	if (!mak4_kind(config, "NSDictionary"))
		return "ERROR: missing or invalid bar.json.\n";
	font = mak4_get(config, "font");
	if (menu && font && !mak4_kind(font, "NSString"))
		return "ERROR: invalid font.\n";
	if ((error = mak4_surface_validate(config)))
		return error;
	assets = mak4_get(config, "panelAssets");
	if (assets && !mak4_panel_margins(MSG(const char *, assets, "UTF8String"),
	    is(mak4_get(config, "location"), "bottom") ? "bottom" : "top", margins))
		return "ERROR: Oxygen panel: unreadable panel assets.\n";
	if (!mak4_flag(mak4_get(config, "integrated")))
		return menu ?
		    "ERROR: the Global Menu runs only in an integrated panel.\n" :
		    "ERROR: status items are hosted only by an integrated panel.\n";
	return NULL;
}

struct mak4_blur
mak4_surface_blur(id config)
{
	struct mak4_blur blur = {15, 150, 5};
	id v, assets;

	if ((v = mak4_get(config, "blurStrength")))
		blur.strength = (int)lround(mak4_double(v));
	if ((v = mak4_get(config, "saturation")))
		blur.saturation = (int)lround(mak4_double(v));
	if ((v = mak4_get(config, "noiseStrength")))
		blur.noise = (int)lround(mak4_double(v));
	/* A Plasma theme can turn KWin's blur behind its panel off. */
	assets = mak4_get(config, "panelAssets");
	if (!mak4_kind(assets, "NSString"))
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
	id length = mak4_get(config, "lengthMode"), align = mak4_get(config, "alignment");
	id v;

	c.location = is(mak4_get(config, "location"), "bottom") ?
	    MAK4_PANEL_LOCATION_BOTTOM : MAK4_PANEL_LOCATION_TOP;
	if ((v = mak4_get(config, "thickness")))
		c.thickness = (int)lround(mak4_double(v));
	c.length = is(length, "fit") ? MAK4_PANEL_FIT : is(length, "custom") ?
	    MAK4_PANEL_CUSTOM : MAK4_PANEL_FILL;
	c.align = is(align, "left") ? MAK4_PANEL_ALIGN_LEFT :
	    is(align, "right") ? MAK4_PANEL_ALIGN_RIGHT : MAK4_PANEL_ALIGN_CENTER;
	c.offset = (int)lround(mak4_double(mak4_get(config, "offset")));
	c.minLength = (int)lround(mak4_double(mak4_get(config, "minLength")));
	c.maxLength = (int)lround(mak4_double(mak4_get(config, "maxLength")));
	c.floating = mak4_flag(mak4_get(config, "floating"));
	if ((v = mak4_get(config, "floatingness")))
		c.floatingness = mak4_double(v);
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

	if (!mak4_kind(values, "NSArray") || MSG(unsigned long, values, "count") != 3)
		return fallback;
	for (i = 0; i < 3; i++) {
		value = MSG1(id, values, "objectAtIndex:", unsigned long, i);
		if (!mak4_kind(value, "NSNumber"))
			return fallback;
		c[i] = mak4_double(value);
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
	id assets = mak4_get(config, "panelAssets");
	double m[4] = {0, 0, 0, 0};

	if (!mak4_kind(assets, "NSString"))
		return insets;
	mak4_panel_margins(MSG(const char *, assets, "UTF8String"),
	    is(mak4_get(config, "location"), "bottom") ? "bottom" : "top", m);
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

	if (mak4_flag(mak4_get(config, "integrated")) && mak4_flag(mak4_get(config, "floating"))) {
		resolved = MSG(id, MSG(id, config, "mutableCopy"), "autorelease");
		MSG2(void, resolved, "setObject:forKey:", id, MSG1(id,
		    CLS("NSNumber"), "numberWithDouble:", double, fullscreen ? 0 :
		    floatingness), id, STR("floatingness"));
	}
	return mak4_surface_layout(resolved, screen, mak4_surface_margins(config));
}
