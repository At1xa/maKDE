/*
 * buttons-export OUTDIR [COLORS [DARK_COLORS]]: renders KDE Oxygen-style
 * window buttons (close, minimize, maximize, restore) as
 * OUTDIR/NAME_STATE[_dark]@{1x,2x}.png using CoreGraphics and ImageIO.
 */
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <ImageIO/ImageIO.h>
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../util.h"
#include "metrics.h"

#define OXYGEN_PI 3.14159265358979323846
#define RGBC(r, g, b) { (r) / 255.0, (g) / 255.0, (b) / 255.0, 1.0, 1 }
#define FX_INACTIVE { 0, 1, 2, 0.0, -0.9, 0.25, 1 }
#define FX_DISABLED { 2, 0, 1, 0.1, 0.0, 0.65, 1 }

enum {
	SHADE_LIGHT,
	SHADE_MIDLIGHT,
	SHADE_MID,
	SHADE_DARK,
	SHADE_SHADOW
};

enum {
	BTN_CLOSE,
	BTN_MINIMIZE,
	BTN_MAXIMIZE,
	BTN_RESTORE
};

enum {
	ST_ACTIVE,
	ST_INACTIVE,
	ST_HOVER,
	ST_PRESSED,
	ST_DISABLED
};

struct rgba {
	double r, g, b, a;
	int valid;
};

struct hcy {
	double h, c, y, a;
};

struct effects {
	int intensity, color, contrast;
	double intensity_amount, color_amount, contrast_amount;
	int enabled;
};

struct scheme {
	struct rgba button_bg, button_text, window_bg, window_text;
	struct rgba view_bg, decoration_hover, negative_text;
	double contrast;
	struct effects inactive, disabled;
};

char *argv0 = "buttons-export";

static const double hcy_yc[3] = { 0.2126, 0.7152, 0.0722 };

static const struct scheme default_schemes[2] = {
	{ RGBC(223, 220, 217), RGBC(34, 31, 30), RGBC(214, 210, 208),
	  RGBC(34, 31, 30), RGBC(255, 255, 255), RGBC(110, 214, 255),
	  RGBC(191, 3, 3), 0.7, FX_INACTIVE, FX_DISABLED },
	{ RGBC(57, 53, 50), RGBC(255, 234, 225), RGBC(38, 36, 35),
	  RGBC(255, 232, 223), RGBC(30, 29, 29), RGBC(255, 229, 208),
	  RGBC(191, 3, 3), 0.7, FX_INACTIVE, FX_DISABLED }
};

static struct rgba
rgba_f(double r, double g, double b, double a)
{
	struct rgba c = { r, g, b, a, 1 };

	return c;
}

static double
clamp01(double a)
{
	return a < 1.0 ? (a > 0.0 ? a : 0.0) : 1.0;
}

static double
hcy_gamma(double n)
{
	return pow(clamp01(n), 2.2);
}

static double
hcy_igamma(double n)
{
	return pow(clamp01(n), 1.0 / 2.2);
}

static double
color_luma(struct rgba c)
{
	return hcy_gamma(c.r) * hcy_yc[0] + hcy_gamma(c.g) * hcy_yc[1] +
	       hcy_gamma(c.b) * hcy_yc[2];
}

static struct hcy
color_to_hcy(struct rgba c)
{
	double r = hcy_gamma(c.r), g = hcy_gamma(c.g), b = hcy_gamma(c.b);
	double p = fmax(fmax(r, g), b), n = fmin(fmin(r, g), b);
	double d = 6.0 * (p - n);
	struct hcy out;

	out.a = c.a;
	out.y = r * hcy_yc[0] + g * hcy_yc[1] + b * hcy_yc[2];
	if (n == p)
		out.h = 0.0;
	else if (r == p)
		out.h = (g - b) / d;
	else if (g == p)
		out.h = ((b - r) / d) + (1.0 / 3.0);
	else
		out.h = ((r - g) / d) + (2.0 / 3.0);
	out.c = (r == g && g == b) ?
	                0.0 :
	                fmax((out.y - n) / out.y, (p - out.y) / (1.0 - out.y));
	return out;
}

static struct rgba
hcy_to_color(struct hcy in)
{
	static const int perm[6][3] = {
		{ 0, 1, 2 }, { 1, 0, 2 }, { 1, 2, 0 },
		{ 2, 1, 0 }, { 2, 0, 1 }, { 0, 2, 1 }
	};
	double rem = fmod(in.h, 1.0);
	double h = rem < 0.0 ? 1.0 + rem : (rem > 0.0 ? rem : 0.0);
	double c = clamp01(in.c), y = clamp01(in.y), hs = h * 6.0;
	int s = (int)hs;
	double th, tm, tp, to, tn, rgb[3] = { 0 };

	if (s < 0)
		s = 0;
	else if (s > 5)
		s = 5;
	th = (s & 1) ? (double)(s + 1) - hs : hs - (double)s;
	tm = hcy_yc[perm[s][0]] + hcy_yc[perm[s][1]] * th;
	if (tm >= y) {
		tp = y + y * c * (1.0 - tm) / tm;
		to = y + y * c * (th - tm) / tm;
		tn = y - (y * c);
	} else {
		tp = y + (1.0 - y) * c;
		to = y + (1.0 - y) * c * (th - tm) / (1.0 - tm);
		tn = y - (1.0 - y) * c * tm / (1.0 - tm);
	}
	rgb[perm[s][0]] = hcy_igamma(tp);
	rgb[perm[s][1]] = hcy_igamma(to);
	rgb[perm[s][2]] = hcy_igamma(tn);
	return rgba_f(rgb[0], rgb[1], rgb[2], in.a);
}

static double
contrast_for_luma(double y1, double y2)
{
	return y1 > y2 ? (y1 + 0.05) / (y2 + 0.05) : (y2 + 0.05) / (y1 + 0.05);
}

static double
contrast_ratio(struct rgba c1, struct rgba c2)
{
	return contrast_for_luma(color_luma(c1), color_luma(c2));
}

static struct rgba
mix_color(struct rgba c1, struct rgba c2, double bias)
{
	double a, r, g, b;

	if (bias <= 0.0 || isnan(bias))
		return c1;
	if (bias >= 1.0)
		return c2;
	a = c1.a + (c2.a - c1.a) * bias;
	if (a <= 0.0)
		return rgba_f(0.0, 0.0, 0.0, 0.0);
	r = clamp01(c1.r * c1.a + (c2.r * c2.a - c1.r * c1.a) * bias) / a;
	g = clamp01(c1.g * c1.a + (c2.g * c2.a - c1.g * c1.a) * bias) / a;
	b = clamp01(c1.b * c1.a + (c2.b * c2.a - c1.b * c1.a) * bias) / a;
	return rgba_f(r, g, b, a);
}

static struct rgba
hcy_adjust(struct rgba color, double ky, double dy, double kc)
{
	struct hcy c = color_to_hcy(color);

	c.y = clamp01(c.y * ky + dy);
	c.c = clamp01(c.c * kc);
	return hcy_to_color(c);
}

static struct rgba
scheme_shade(struct rgba color, int role, double contrast)
{
	static const double lo_b[5] = { 0.05, 0.03, 0.01, 0.02, 0.03 };
	static const double lo_k[5] = { 0.95, 0.60, 0.20, 0.40, 0.60 };
	static const double hi_b[5] = { -0.04, -0.02, -0.04, -0.06, -0.10 };
	static const double hi_k[5] = { -0.40, -0.20, -0.40, -0.60, -0.90 };
	double y = color_luma(color), light_amt, dark_amt;

	contrast = contrast < 1.0 ? (contrast > -1.0 ? contrast : -1.0) : 1.0;
	if (y < 0.006)
		return hcy_adjust(color, 1.0,
		                  lo_b[role] + lo_k[role] * contrast, 1.0);
	if (y > 0.93)
		return hcy_adjust(color, 1.0,
		                  hi_b[role] + hi_k[role] * contrast, 1.0);
	light_amt = (0.05 + y * 0.55) * (0.25 + contrast * 0.75);
	dark_amt = -y * (0.55 + contrast * 0.35);
	if (role == SHADE_LIGHT)
		return hcy_adjust(color, 1.0, light_amt, 1.0);
	if (role == SHADE_MIDLIGHT)
		return hcy_adjust(color, 1.0,
		                  (0.15 + 0.35 * (1.0 - y)) * light_amt, 1.0);
	if (role == SHADE_MID)
		return hcy_adjust(color, 1.0, (0.35 + 0.15 * y) * dark_amt,
		                  1.0);
	if (role == SHADE_DARK)
		return hcy_adjust(color, 1.0, dark_amt, 1.0);
	return hcy_adjust(hcy_adjust(color, 1.0, dark_amt, 1.0),
	                  1.0 - (0.5 + 0.3 * y), 0.0, 1.0);
}

static struct rgba
kde4_tint(struct rgba base, struct rgba color, double amount)
{
	double base_luma, ri, target, lo = 0.0, hi = 1.0, a;
	struct rgba result = base;
	struct hcy h;
	int i;

	if (amount <= 0.0 || isnan(amount))
		return base;
	if (amount >= 1.0)
		return color;
	base_luma = color_luma(base);
	ri = contrast_for_luma(base_luma, color_luma(color));
	target = 1.0 + (ri + 1.0) * amount * amount * amount;
	for (i = 0; i < 12; i++) {
		a = 0.5 * (lo + hi);
		h = color_to_hcy(mix_color(base, color, pow(a, 0.3)));
		h.y = base_luma + (h.y - base_luma) * a;
		result = hcy_to_color(h);
		if (contrast_ratio(base, result) > target)
			hi = a;
		else
			lo = a;
	}
	return result;
}

static struct rgba
fx_background(struct effects fx, struct rgba c)
{
	if (!fx.enabled)
		return c;
	if (fx.intensity == 2)
		c = hcy_adjust(c, 1.0 - fx.intensity_amount, 0.0, 1.0);
	if (fx.color == 1)
		c = hcy_adjust(c, 1.0, 0.0, 1.0 - fx.color_amount);
	return c;
}

static struct rgba
fx_foreground(struct effects fx, struct rgba fg, struct rgba bg)
{
	if (!fx.enabled)
		return fg;
	if (fx.contrast == 1)
		fg = mix_color(fg, bg, fx.contrast_amount);
	else if (fx.contrast == 2)
		fg = kde4_tint(fg, bg, fx.contrast_amount);
	return fx_background(fx, fg);
}

static char *
trim_span(char *s)
{
	size_t n;

	while (*s && isspace((unsigned char)*s))
		s++;
	n = strlen(s);
	while (n > 0 && isspace((unsigned char)s[n - 1]))
		s[--n] = '\0';
	return s;
}

static void
apply_effect_key(struct effects *fx, const char *key, const char *val)
{
	if (!strcmp(key, "Enable"))
		fx->enabled = !strcmp(val, "true") || !strcmp(val, "True") ||
		              !strcmp(val, "TRUE") || !strcmp(val, "1");
	else if (!strcmp(key, "IntensityEffect"))
		fx->intensity = atoi(val);
	else if (!strcmp(key, "IntensityAmount"))
		fx->intensity_amount = strtod(val, NULL);
	else if (!strcmp(key, "ColorEffect"))
		fx->color = atoi(val);
	else if (!strcmp(key, "ColorAmount"))
		fx->color_amount = strtod(val, NULL);
	else if (!strcmp(key, "ContrastEffect"))
		fx->contrast = atoi(val);
	else if (!strcmp(key, "ContrastAmount"))
		fx->contrast_amount = strtod(val, NULL);
}

static int
load_scheme(const char *path, struct scheme *out)
{
	struct rgba hover[3] = { { 0 } };
	struct {
		const char *grp, *key;
		struct rgba *dst;
	} map[9] = {
		{ "Colors:Button", "BackgroundNormal", &out->button_bg },
		{ "Colors:Button", "ForegroundNormal", &out->button_text },
		{ "Colors:Window", "BackgroundNormal", &out->window_bg },
		{ "Colors:Window", "ForegroundNormal", &out->window_text },
		{ "Colors:Window", "DecorationHover", &hover[1] },
		{ "Colors:Window", "ForegroundNegative", &out->negative_text },
		{ "Colors:View", "BackgroundNormal", &out->view_bg },
		{ "Colors:View", "DecorationHover", &hover[2] },
		{ "Colors:Selection", "BackgroundNormal", &hover[0] }
	};
	char *text = read_text(path), *p, *nl, *s, *eq, *key, *val;
	char group[256] = "";
	int i, r, g, b;

	if (!text)
		return 0;
	*out = default_schemes[0];
	for (p = text; *p; p = nl ? nl + 1 : p + strlen(p)) {
		if ((nl = strchr(p, '\n')))
			*nl = '\0';
		s = trim_span(p);
		if (!*s || *s == '#' || *s == ';')
			continue;
		if (s[0] == '[') {
			char *end = strchr(s, ']');

			if (end) {
				*end = '\0';
				snprintf(group, sizeof(group), "%s", s + 1);
			}
			continue;
		}
		if (!(eq = strchr(s, '=')))
			continue;
		*eq = '\0';
		key = trim_span(s);
		val = trim_span(eq + 1);
		for (i = 0; i < 9; i++) {
			if (!strcmp(group, map[i].grp) &&
			    !strcmp(key, map[i].key) &&
			    sscanf(val, " %d , %d , %d", &r, &g, &b) == 3)
				*map[i].dst = rgba_f(r / 255.0, g / 255.0,
				                     b / 255.0, 1.0);
		}
		if (!strcmp(group, "KDE") && !strcmp(key, "contrast"))
			out->contrast = clamp01(strtod(val, NULL) / 10.0);
		else if (!strcmp(group, "ColorEffects:Inactive") ||
		         !strcmp(group, "ColorEffects:Disabled"))
			apply_effect_key(group[13] == 'I' ? &out->inactive :
			                                    &out->disabled,
			                 key, val);
	}
	free(text);
	for (i = 0; i < 3; i++)
		if (hover[i].valid)
			out->decoration_hover = hover[i];
	return 1;
}

static struct rgba
calc_light_color(struct rgba c, double contrast)
{
	return color_luma(scheme_shade(c, SHADE_LIGHT, 0.5)) < color_luma(c) ?
	               c :
	               scheme_shade(c, SHADE_LIGHT, contrast);
}

static struct rgba
calc_dark_color(struct rgba c, double contrast)
{
	if (color_luma(scheme_shade(c, SHADE_MID, 0.5)) > color_luma(c))
		return mix_color(calc_light_color(c, contrast), c,
		                 0.3 + 0.7 * contrast);
	return scheme_shade(c, SHADE_MID, contrast);
}

static struct rgba
calc_shadow_color(struct rgba c, double contrast)
{
	struct rgba mixed = mix_color(rgba_f(0.0, 0.0, 0.0, 1.0), c, c.a);
	struct rgba out =
		color_luma(scheme_shade(c, SHADE_MID, 0.5)) > color_luma(c) ?
			mixed :
			scheme_shade(mixed, SHADE_SHADOW, contrast);

	out.a = c.a;
	return out;
}

static CGGradientRef
make_gradient(CGColorSpaceRef cs, const struct rgba *cols, const CGFloat *locs,
              size_t n)
{
	CGFloat comps[40];
	size_t i;

	for (i = 0; i < n; i++) {
		comps[i * 4 + 0] = cols[i].r;
		comps[i * 4 + 1] = cols[i].g;
		comps[i * 4 + 2] = cols[i].b;
		comps[i * 4 + 3] = cols[i].a;
	}
	return CGGradientCreateWithColorComponents(cs, comps, locs, n);
}

static void
draw_radial(CGContextRef ctx, CGColorSpaceRef cs, const struct rgba *cols,
            const CGFloat *locs, size_t n, CGPoint center, double r0,
            double r1, int size)
{
	CGGradientRef g = make_gradient(cs, cols, locs, n);

	CGContextSaveGState(ctx);
	CGContextAddEllipseInRect(ctx, CGRectMake(0, 0, size, size));
	CGContextClip(ctx);
	CGContextDrawRadialGradient(ctx, g, center, r0, center, r1,
	                            kCGGradientDrawsBeforeStartLocation |
	                                    kCGGradientDrawsAfterEndLocation);
	CGContextRestoreGState(ctx);
	CGGradientRelease(g);
}

static void
draw_linear(CGContextRef ctx, CGColorSpaceRef cs, struct rgba c0,
            struct rgba c1, double y0, double y1)
{
	struct rgba cols[2] = { c0, c1 };
	CGFloat locs[2] = { 0.0, 1.0 };
	CGGradientRef g = make_gradient(cs, cols, locs, 2);

	CGContextDrawLinearGradient(ctx, g, CGPointMake(0.0, y0),
	                            CGPointMake(0.0, y1),
	                            kCGGradientDrawsBeforeStartLocation |
	                                    kCGGradientDrawsAfterEndLocation);
	CGGradientRelease(g);
}

static void
draw_shadow(CGContextRef ctx, CGColorSpaceRef cs, struct rgba color, int size)
{
	double m = (double)(size - 2) * 0.5, k0 = (m - 4.0) / m;
	struct rgba cols[9];
	CGFloat locs[9];
	int i;

	for (i = 0; i < 8; i++) {
		double a = (cos(OXYGEN_PI * i * 0.125) + 1.0) * 0.30 * 1.5;

		locs[i] = (CGFloat)i * 0.125;
		cols[i] = color;
		cols[i].a *= a;
	}
	locs[8] = 1.0;
	cols[8] = color;
	cols[8].a = 0.0;
	draw_radial(ctx, cs, cols, locs, 9, CGPointMake(m + 1.0, m + 1.8),
	            k0 * m, m, size);
}

static void
draw_outer_glow(CGContextRef ctx, CGColorSpaceRef cs, struct rgba color,
                int size)
{
	double m = (double)size * 0.5, width = 3.0;
	double bias = 0.6 * 14.0 / (double)size, gm = m + bias - 0.9;
	double k0 = (m - width + bias) / gm;
	struct rgba cols[8];
	CGFloat locs[8];
	int i;

	for (i = 0; i < 8; i++) {
		locs[i] = (CGFloat)i / 8.0;
		cols[i] = color;
		cols[i].a *= 1.0 - sqrt((double)i / 8.0);
	}
	draw_radial(ctx, cs, cols, locs, 8, CGPointMake(m, m), k0 * gm, gm,
	            size);
	CGContextSaveGState(ctx);
	CGContextSetBlendMode(ctx, kCGBlendModeDestinationOut);
	CGContextSetRGBFillColor(ctx, 0.0, 0.0, 0.0, 1.0);
	CGContextFillEllipseInRect(
		ctx, CGRectMake(width + 0.5, width + 0.5,
		                (double)size - (width + 0.5) - (width + 1.0),
		                (double)size - (width + 0.5) - (width + 1.0)));
	CGContextRestoreGState(ctx);
}

static void
windeco_button(CGContextRef ctx, CGColorSpaceRef cs, struct rgba color,
               struct rgba glow, int sunken, double contrast)
{
	struct rgba light = calc_light_color(color, contrast);
	struct rgba dark = calc_dark_color(color, contrast);
	double pen = 0.7;

	CGContextSaveGState(ctx);
	CGContextSaveGState(ctx);
	CGContextTranslateCTM(ctx, 0.0, -1.4);
	draw_shadow(ctx, cs, calc_shadow_color(color, contrast), 21);
	if (glow.valid)
		draw_outer_glow(ctx, cs, glow, 21);
	CGContextRestoreGState(ctx);
	CGContextScaleCTM(ctx, 21.0 / 18.0, 21.0 / 18.0);
	CGContextTranslateCTM(ctx, 0.0, 0.5 - 0.668);

	CGContextSaveGState(ctx);
	CGContextAddEllipseInRect(
		ctx, CGRectMake(0.5 * (18.0 - 12.33), 1.665, 12.33, 12.33));
	CGContextClip(ctx);
	draw_linear(ctx, cs, sunken ? dark : light, sunken ? light : dark,
	            1.665, 12.33 + 1.665);
	CGContextRestoreGState(ctx);

	CGContextSaveGState(ctx);
	CGContextAddEllipseInRect(ctx, CGRectMake(0.5 * (18.0 - 12.33 + pen),
	                                          1.665 + pen, 12.33 - pen,
	                                          12.33 - pen));
	CGContextSetLineWidth(ctx, pen);
	CGContextReplacePathWithStrokedPath(ctx);
	CGContextClip(ctx);
	draw_linear(ctx, cs, light, dark, 1.665, 2.0 * 12.33 + 1.665);
	CGContextRestoreGState(ctx);
	CGContextRestoreGState(ctx);
}

static void
draw_icon(CGContextRef ctx, CGColorSpaceRef cs, struct rgba c, int kind)
{
	static const double segs[3][2][4] = {
		[BTN_CLOSE] = { { 7.5, 7.5, 13.5, 13.5 },
		                { 13.5, 7.5, 7.5, 13.5 } },
		[BTN_MINIMIZE] = { { 7.5, 9.5, 10.5, 12.5 },
		                   { 10.5, 12.5, 13.5, 9.5 } },
		[BTN_MAXIMIZE] = { { 7.5, 11.5, 10.5, 8.5 },
		                   { 10.5, 8.5, 13.5, 11.5 } }
	};
	static const double diamond[4][2] = {
		{ 9.0, 6.0 }, { 12.0, 9.0 }, { 9.0, 12.0 }, { 6.0, 9.0 }
	};
	CGFloat comps[4] = { c.r, c.g, c.b, c.a };
	CGColorRef col = CGColorCreate(cs, comps);
	int i;

	CGContextSetStrokeColorWithColor(ctx, col);
	CGColorRelease(col);
	if (kind == BTN_RESTORE) {
		CGContextSaveGState(ctx);
		CGContextTranslateCTM(ctx, 1.5, 1.5);
		CGContextBeginPath(ctx);
		CGContextMoveToPoint(ctx, diamond[0][0], diamond[0][1]);
		for (i = 1; i < 4; i++)
			CGContextAddLineToPoint(ctx, diamond[i][0],
			                        diamond[i][1]);
		CGContextClosePath(ctx);
		CGContextStrokePath(ctx);
		CGContextRestoreGState(ctx);
		return;
	}
	for (i = 0; i < 2; i++) {
		CGContextBeginPath(ctx);
		CGContextMoveToPoint(ctx, segs[kind][i][0], segs[kind][i][1]);
		CGContextAddLineToPoint(ctx, segs[kind][i][2],
		                        segs[kind][i][3]);
		CGContextStrokePath(ctx);
	}
}

static CGContextRef
new_bitmap_ctx(CGColorSpaceRef cs, int w, int h)
{
	CGContextRef ctx = CGBitmapContextCreate(
		NULL, (size_t)w, (size_t)h, 8, (size_t)w * 4, cs,
		(CGBitmapInfo)(kCGImageAlphaPremultipliedFirst |
		               kCGBitmapByteOrder32Little));

	if (!ctx)
		die("CGBitmapContextCreate failed");
	CGContextSetAllowsAntialiasing(ctx, true);
	CGContextSetShouldAntialias(ctx, true);
	return ctx;
}

static void
write_png(CGImageRef img, const char *path)
{
	CFURLRef url = CFURLCreateFromFileSystemRepresentation(
		NULL, (const UInt8 *)path, (CFIndex)strlen(path), false);
	CGImageDestinationRef dst;
	int ok;

	if (!url)
		die("cannot write %s", path);
	dst = CGImageDestinationCreateWithURL(url, CFSTR("public.png"), 1,
	                                      NULL);
	CFRelease(url);
	if (!dst)
		die("cannot write %s", path);
	CGImageDestinationAddImage(dst, img, NULL);
	ok = CGImageDestinationFinalize(dst);
	CFRelease(dst);
	if (!ok)
		die("cannot write %s", path);
}

static void
render_button(int kind, int state, int size, int scale,
              const struct scheme *scheme, const char *out_path)
{
	struct rgba active_base =
		kind == BTN_CLOSE ? scheme->window_bg : scheme->button_bg;
	struct rgba active_text =
		kind == BTN_CLOSE ? scheme->window_text : scheme->button_text;
	struct rgba base = active_base, color = active_text, glow = { 0 };
	int slab_size = 21 * size / 22;
	double offset = 0.5 * (size - slab_size);
	int img_px = size * scale, slab_px = slab_size * scale;
	long ox = lround(offset * scale);
	CGColorSpaceRef cs;
	CGContextRef slab, ctx;
	CGImageRef slab_img, out_img;

	if (state == ST_INACTIVE) {
		struct rgba inactive_text = fx_foreground(
			scheme->inactive, active_text, active_base);
		double ref_ratio = contrast_ratio(
			active_base, mix_color(active_base, active_text, 0.4));
		double target = ref_ratio > 2.5 ? ref_ratio : 2.5;

		base = fx_background(scheme->inactive, active_base);
		if (contrast_ratio(base, inactive_text) >= target) {
			double lo = 0.0, hi = 1.0;
			int i;

			for (i = 0; i < 16; i++) {
				double a = 0.5 * (lo + hi), ratio;

				color = mix_color(base, inactive_text, a);
				ratio = contrast_ratio(base, color);
				if (fabs(ratio - target) < 0.01)
					break;
				if (ratio > target)
					hi = a;
				else
					lo = a;
			}
		} else {
			color = inactive_text;
		}
	} else if (state == ST_DISABLED) {
		base = fx_background(scheme->disabled, active_base);
		color = fx_foreground(scheme->disabled, active_text,
		                      active_base);
	}
	if (state == ST_HOVER || state == ST_PRESSED) {
		glow = kind == BTN_CLOSE ? scheme->negative_text :
		                           scheme->decoration_hover;
		color = glow;
	}

	if (!(cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB)))
		die("CGColorSpaceCreateWithName failed");
	slab = new_bitmap_ctx(cs, slab_px, slab_px);
	ctx = new_bitmap_ctx(cs, img_px, img_px);

	CGContextTranslateCTM(slab, 0.0, (double)slab_px);
	CGContextScaleCTM(slab, 1.0, -1.0);
	CGContextScaleCTM(slab, (double)slab_px / 21.0,
	                  (double)slab_px / 21.0);
	windeco_button(slab, cs, base, glow, state == ST_PRESSED,
	               scheme->contrast);
	if (!(slab_img = CGBitmapContextCreateImage(slab)))
		die("CGBitmapContextCreateImage failed");
	CGContextRelease(slab);

	CGContextSetInterpolationQuality(ctx, kCGInterpolationNone);
	CGContextDrawImage(ctx,
	                   CGRectMake((double)ox,
	                              (double)(img_px - ox - slab_px),
	                              (double)slab_px, (double)slab_px),
	                   slab_img);
	CGImageRelease(slab_img);

	CGContextTranslateCTM(ctx, 0.0, (double)img_px);
	CGContextScaleCTM(ctx, 1.0, -1.0);
	CGContextTranslateCTM(ctx, offset * scale, offset * scale);
	CGContextScaleCTM(ctx, (double)img_px / 22.0, (double)img_px / 22.0);
	CGContextSetLineWidth(ctx, 1.2);
	CGContextSetLineCap(ctx, kCGLineCapRound);
	CGContextSetLineJoin(ctx, kCGLineJoinRound);

	CGContextTranslateCTM(ctx, 0.0, 1.5);
	draw_icon(ctx, cs, calc_light_color(base, scheme->contrast), kind);
	CGContextTranslateCTM(ctx, 0.0, -1.5);
	draw_icon(ctx, cs, color, kind);

	if (!(out_img = CGBitmapContextCreateImage(ctx)))
		die("CGBitmapContextCreateImage failed");
	CGContextRelease(ctx);
	CGColorSpaceRelease(cs);
	write_png(out_img, out_path);
	CGImageRelease(out_img);
}

int
main(int argc, char **argv)
{
	static const char *const kinds[4] = { "close", "minimize", "maximize",
	                                      "restore" };
	static const char *const states[5] = { "active", "inactive", "hover",
	                                       "pressed", "disabled" };
	struct scheme schemes[2];
	int size = MAK4_BUTTON_LOGICAL_SIZE, count = 0, k, s, scale, dark;

	if (argc < 2 || argc > 4) {
		fputs("usage: buttons-export OUTDIR [COLORS [DARK_COLORS]]\n",
		      stderr);
		return 2;
	}
	schemes[0] = default_schemes[0];
	schemes[1] = default_schemes[1];
	if (argc >= 3) {
		if (!load_scheme(argv[2], &schemes[0]))
			die("cannot read color scheme %s", argv[2]);
		if (argc == 4) {
			if (!load_scheme(argv[3], &schemes[1]))
				die("cannot read color scheme %s", argv[3]);
		} else {
			const char *slash = strrchr(argv[2], '/');
			const char *bn = slash ? slash + 1 : argv[2];
			size_t dir_len = (size_t)(bn - argv[2]);

			schemes[1] = schemes[0];
			if (!strcmp(bn, "Oxygen.colors")) {
				char *sib = pathf("%.*sOxygenDark.colors",
				                  (int)dir_len, argv[2]);

				load_scheme(sib, &schemes[1]);
				free(sib);
			}
		}
	}
	mkdir_p(argv[1]);
	for (k = 0; k < 4; k++) {
		for (s = 0; s < 5; s++) {
			for (scale = 1; scale <= 2; scale++) {
				for (dark = 0; dark <= 1; dark++) {
					char *path = pathf(
						"%s/%s_%s%s@%dx.png", argv[1],
						kinds[k], states[s],
						dark ? "_dark" : "", scale);

					render_button(k, s, size, scale,
					              &schemes[dark], path);
					free(path);
					count++;
				}
			}
		}
	}
	printf("Wrote %d button images to %s\n", count, argv[1]);
	return 0;
}
