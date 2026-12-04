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
#define NUMBER(name) { CFSTR(#name), "ERROR: invalid panel " #name ".\n" }
#define FLAG(name) { CFSTR(#name), "ERROR: " #name " must be a boolean.\n" }
#define REPLACED(name)                                                     \
        { CFSTR(#name),                                                    \
          "ERROR: " #name                                                  \
          " was replaced by Plasma's panel options (location, thickness, " \
          "lengthMode, alignment, offset, minLength, maxLength, "          \
          "floating).\n" }

id
mak4_surface_read(id path, unsigned long options)
{
	id data = MSG1(id, CLS("NSData"), "dataWithContentsOfFile:", id, path);
	return data ? MSG3(id, CLS("NSJSONSerialization"),
	                   "JSONObjectWithData:options:error:", id, data,
	                   unsigned long, options, id *, NULL) :
	              0;
}

id
mak4_surface_configuration(id root, unsigned long options)
{
	const char *value = getenv("MAK4_MENU_CONFIG");
	id path = STR(value ? value : "config/panel.json");

	if (!path || !root)
		return 0;
	if (!MSG(BOOL, path, "isAbsolutePath"))
		path = MSG1(id, root, "stringByAppendingPathComponent:", id,
		            path);
	return mak4_surface_read(path, options);
}

static int
is(id value, const char *text)
{
	return mak4_kind(value, "NSString") &&
	       !strcmp(MSG(const char *, value, "UTF8String"), text);
}

static int
is_number(id v)
{
	return mak4_kind(v, "NSNumber") && v != (id)kCFBooleanTrue &&
	       v != (id)kCFBooleanFalse && isfinite(mak4_double(v));
}

static int
is_dark_background(id values)
{
	double c[3];
	unsigned long i;
	id value;

	if (!mak4_kind(values, "NSArray") || mak4_count(values) != 3)
		return 1;
	for (i = 0; i < 3; i++) {
		value = mak4_at(values, i);
		if (!is_number(value))
			return 1;
		c[i] = mak4_double(value);
		if (c[i] < 0 || c[i] > 1)
			return 1;
	}
	return 0.2126 * c[0] + 0.7152 * c[1] + 0.0722 * c[2] < 127.0 / 255.0;
}

static int
choice_idx(id value, const char *const *values, size_t n)
{
	size_t i;

	for (i = 0; i < n; i++)
		if (is(value, values[i]))
			return (int)i;
	return -1;
}

const char *
mak4_surface_validate(id config)
{
	static const struct field {
		CFStringRef key;
		const char *error;
	} numbers[] = { NUMBER(thickness),  NUMBER(offset),
	                NUMBER(minLength),  NUMBER(maxLength),
	                NUMBER(fontSize),   NUMBER(blurStrength),
	                NUMBER(saturation), NUMBER(noiseStrength) };
	static const char *const locations[] = { "top", "bottom" };
	static const char *const modes[] = { "adaptive", "opaque",
	                                     "translucent" };
	static const char *const lengths[] = { "fill", "fit", "custom" };
	static const char *const aligns[] = { "left", "center", "right" };
	static const struct {
		CFStringRef key;
		const char *const *v;
		size_t n;
		const char *error;
	} choices[] = {
		{ CFSTR("location"), locations, LEN(locations),
		  "ERROR: invalid location.\n" },
		{ CFSTR("opacityMode"), modes, LEN(modes),
		  "ERROR: invalid opacityMode.\n" },
		{ CFSTR("lengthMode"), lengths, LEN(lengths),
		  "ERROR: invalid lengthMode.\n" },
		{ CFSTR("alignment"), aligns, LEN(aligns),
		  "ERROR: invalid alignment.\n" },
	};
	static const struct field flags[] = { FLAG(floating),
	                                      FLAG(customViews),
	                                      FLAG(windowlessButtons),
	                                      FLAG(shadow),
	                                      FLAG(clock),
	                                      FLAG(integrated),
	                                      FLAG(fullscreenReveal),
	                                      FLAG(backgroundContrast) };
	static const struct field contrasts[] = {
		{ CFSTR("contrast"),
		  "ERROR: contrast must be a number from 0 to 10.\n" },
		{ CFSTR("intensity"),
		  "ERROR: intensity must be a number from 0 to 10.\n" },
		{ CFSTR("contrastSaturation"),
		  "ERROR: contrastSaturation must be a number from 0 to "
		  "10.\n" },
	};
	static const struct field replaced[] = {
		REPLACED(edge), REPLACED(height), REPLACED(x),
		REPLACED(y),    REPLACED(width),  REPLACED(panelStyle)
	};
	static const struct field strings[] = {
		{ CFSTR("taskAssets"), "ERROR: invalid taskAssets.\n" },
		{ CFSTR("panelAssets"), "ERROR: invalid panelAssets.\n" },
		{ CFSTR("backgroundOwner"),
		  "ERROR: invalid backgroundOwner.\n" },
	};
	id v, yes = (id)kCFBooleanTrue, no = (id)kCFBooleanFalse;
	size_t i;

	for (i = 0; i < LEN(strings); i++)
		if ((v = mak4_get_key(config, strings[i].key)) &&
		    (!mak4_kind(v, "NSString") || !mak4_length(v)))
			return strings[i].error;
	for (i = 0; i < LEN(numbers); i++)
		if ((v = mak4_get_key(config, numbers[i].key)) &&
		    (!is_number(v) || mak4_double(v) < 0))
			return numbers[i].error;
	/* panelCovered pins the covered state (Panel.qml:191). */
	if ((v = mak4_get(config, "floating")) && !mak4_kind(v, "NSNumber"))
		return "ERROR: invalid floating.\n";
	if ((v = mak4_get(config, "panelCovered")) &&
	    !mak4_kind(v, "NSNumber"))
		return "ERROR: invalid panelCovered.\n";
	for (i = 0; i < LEN(choices); i++)
		if ((v = mak4_get_key(config, choices[i].key)) &&
		    choice_idx(v, choices[i].v, choices[i].n) < 0)
			return choices[i].error;
	if ((v = mak4_get(config, "blurStrength")) &&
	    (mak4_double(v) < 0 || mak4_double(v) > 15))
		return "ERROR: blurStrength is KWin's 0 to 15.\n";
	if ((v = mak4_get(config, "saturation")) &&
	    (mak4_double(v) < 100 || mak4_double(v) > 500))
		return "ERROR: saturation is KWin's blur Saturation, 100 to "
		       "500.\n";
	if ((v = mak4_get(config, "noiseStrength")) && mak4_double(v) > 14)
		return "ERROR: noiseStrength is KWin's blur NoiseStrength, 0 "
		       "to 14.\n";
	for (i = 0; i < LEN(contrasts); i++)
		if ((v = mak4_get_key(config, contrasts[i].key)) &&
		    (!is_number(v) || mak4_double(v) < 0 ||
		     mak4_double(v) > 10))
			return contrasts[i].error;
	for (i = 0; i < LEN(flags); i++)
		if ((v = mak4_get_key(config, flags[i].key)) && v != yes &&
		    v != no)
			return flags[i].error;
	for (i = 0; i < LEN(replaced); i++)
		if (mak4_get_key(config, replaced[i].key))
			return replaced[i].error;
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
	if (assets &&
	    !mak4_panel_margins(MSG(const char *, assets, "UTF8String"),
	                        is(mak4_get(config, "location"), "bottom") ?
	                                "bottom" :
	                                "top",
	                        margins))
		return "ERROR: panel: unreadable panel assets.\n";
	if (!mak4_flag(mak4_get(config, "integrated")))
		return menu ? "ERROR: the Global Menu runs only in an "
		              "integrated panel.\n" :
		              "ERROR: status items are hosted only by an "
		              "integrated panel.\n";
	return NULL;
}

struct mak4_blur
mak4_surface_blur(id config)
{
	struct mak4_blur blur = { 15, 100, 5, { 0, 1.0, 1.0, 1.0 } };
	struct mak4_panel_theme theme;
	id assets, v, vc, vi, vs, vsat;
	int bg_contrast, dark, has_override;

	assets = mak4_get(config, "panelAssets");
	theme = mak4_panel_theme_read(
		mak4_kind(assets, "NSString") ?
			MSG(const char *, assets, "UTF8String") :
			NULL);
	if ((v = mak4_get(config, "blurStrength")))
		blur.strength = (int)lround(mak4_double(v));
	if (blur.strength < 0)
		blur.strength = 0;
	if (blur.strength > 15)
		blur.strength = 15;
	if (!theme.blurBehind)
		blur.strength = 0;
	if ((v = mak4_get(config, "noiseStrength")))
		blur.noise = (int)lround(mak4_double(v));
	if (blur.noise < 0)
		blur.noise = 0;
	if (blur.noise > 14)
		blur.noise = 14;
	v = mak4_get(config, "backgroundContrast");
	bg_contrast = v ? mak4_flag(v) : 1;
	dark = is_dark_background(mak4_get(config, "background"));
	vc = mak4_get(config, "contrast");
	vi = mak4_get(config, "intensity");
	vs = mak4_get(config, "contrastSaturation");
	vsat = mak4_get(config, "saturation");
	has_override = is_number(vc) || is_number(vi) || is_number(vs);
	if (has_override || (bg_contrast && theme.contrastEnabled)) {
		blur.contrast.enabled = 1;
		blur.contrast.contrast = is_number(vc) ? mak4_double(vc) :
		                         isfinite(theme.contrast) ?
		                                         theme.contrast :
		                                         (dark ? 0.45 : 0.3);
		blur.contrast.intensity = is_number(vi) ? mak4_double(vi) :
		                          isfinite(theme.intensity) ?
		                                          theme.intensity :
		                                          (dark ? 0.6 : 1.4);
		blur.contrast.saturation = is_number(vs) ? mak4_double(vs) :
		                           isfinite(theme.saturation) ?
		                                           theme.saturation :
		                                           1.7;
	} else if (is_number(vsat)) {
		blur.contrast =
			(struct mak4_contrast){ 1, 1.0, 1.0,
			                        mak4_double(vsat) / 100.0 };
	} else {
		blur.contrast = (struct mak4_contrast){ 0, 1.0, 1.0, 1.0 };
	}
	blur.saturation = (int)lround(blur.contrast.saturation * 100.0);
	return blur;
}

struct mak4_panel_config
mak4_surface_config(id config)
{
	struct mak4_panel_config c = mak4_panel_default_config;
	id length = mak4_get(config, "lengthMode"),
	   align = mak4_get(config, "alignment"), v;

	c.location = is(mak4_get(config, "location"), "bottom") ?
	                     MAK4_PANEL_LOCATION_BOTTOM :
	                     MAK4_PANEL_LOCATION_TOP;
	if ((v = mak4_get(config, "thickness")))
		c.thickness = (int)lround(mak4_double(v));
	c.length = is(length, "fit")    ? MAK4_PANEL_FIT :
	           is(length, "custom") ? MAK4_PANEL_CUSTOM :
	                                  MAK4_PANEL_FILL;
	c.align = is(align, "left")  ? MAK4_PANEL_ALIGN_LEFT :
	          is(align, "right") ? MAK4_PANEL_ALIGN_RIGHT :
	                               MAK4_PANEL_ALIGN_CENTER;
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
	struct mak4_panel_rect display = { (int)lround(CGRectGetMinX(screen)),
	                                   0, (int)lround(screen.size.width),
	                                   (int)lround(screen.size.height) };
	struct mak4_panel_geometry g = mak4_panel_layout(
		mak4_surface_config(config), display, display.w, fixed, 0);
	/* Qt's y grows down from screen top; Cocoa's up from bottom. */
	CGRect w = CGRectMake(g.window.x,
	                      CGRectGetMaxY(screen) - g.window.y - g.window.h,
	                      g.window.w, g.window.h);

	return (struct mak4_surface){
		w,
		CGRectMake(CGRectGetMinX(w) + g.frame.x,
		           CGRectGetMaxY(w) - g.frame.y - g.frame.h, g.frame.w,
		           g.frame.h),
		CGRectMake(CGRectGetMinX(w) + g.content.left,
		           CGRectGetMinY(w) + g.content.bottom,
		           w.size.width - g.content.left - g.content.right,
		           w.size.height - g.content.top - g.content.bottom),
		g.borders,
		g.frame.h,
		g
	};
}

id
mak4_surface_color(id values, id fallback)
{
	double c[3];
	unsigned long i;
	id value;

	if (!mak4_kind(values, "NSArray") || mak4_count(values) != 3)
		return fallback;
	for (i = 0; i < 3; i++) {
		value = mak4_at(values, i);
		if (!mak4_kind(value, "NSNumber"))
			return fallback;
		c[i] = mak4_double(value);
		if (!isfinite(c[i]) || c[i] < 0 || c[i] > 1)
			return fallback;
	}
	return MSG4(id, CLS("NSColor"),
	            "colorWithSRGBRed:green:blue:alpha:", CGFloat, c[0],
	            CGFloat, c[1], CGFloat, c[2], CGFloat, 1);
}

struct mak4_panel_insets
mak4_surface_margins(id config)
{
	struct mak4_panel_insets insets = { 0, 0, 0, 0 };
	id assets = mak4_get(config, "panelAssets");
	double m[4] = { 0, 0, 0, 0 };

	if (!mak4_kind(assets, "NSString"))
		return insets;
	mak4_panel_margins(
		MSG(const char *, assets, "UTF8String"),
		is(mak4_get(config, "location"), "bottom") ? "bottom" : "top",
		m);
	return (struct mak4_panel_insets){ (int)lround(m[0]),
	                                   (int)lround(m[1]),
	                                   (int)lround(m[2]),
	                                   (int)lround(m[3]) };
}

struct mak4_surface
mak4_surface_for(id config, CGRect screen, int fullscreen, double floatingness)
{
	id resolved = config;

	if (mak4_flag(mak4_get(config, "integrated")) &&
	    mak4_flag(mak4_get(config, "floating"))) {
		resolved =
			MSG(id, MSG(id, config, "mutableCopy"), "autorelease");
		mak4_put(resolved, "floatingness",
		         mak4_number(fullscreen ? 0 : floatingness));
	}
	return mak4_surface_layout(resolved, screen,
	                           mak4_surface_margins(config));
}
