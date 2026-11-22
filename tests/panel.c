#include <CoreGraphics/CoreGraphics.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../src/dock/frame.h"
#include "../src/image.h"
#include "../src/menubar/panel-geometry.h"
#include "../src/menubar/panel-image.h"
#include "check.h"

static int
rect_same(struct mak4_panel_rect a, struct mak4_panel_rect b)
{
	return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h;
}

static int
insets_same(struct mak4_panel_insets a, struct mak4_panel_insets b)
{
	return a.left == b.left && a.top == b.top &&
	    a.right == b.right && a.bottom == b.bottom;
}

static int
rectf_near(struct mak4_panel_rectf a, struct mak4_panel_rectf b)
{
	return fabs(a.x - b.x) < 1e-9 && fabs(a.y - b.y) < 1e-9 &&
	    fabs(a.w - b.w) < 1e-9 && fabs(a.h - b.h) < 1e-9;
}

static const struct mak4_panel_rect geom_screen = {0, 0, 1440, 900};
static const struct mak4_panel_insets oxygen_margins = {6, 6, 6, 6};

static struct mak4_panel_config
make_panel(int thickness, int floating, double floatingness)
{
	struct mak4_panel_config c = mak4_panel_default_config;

	c.thickness = thickness;
	c.floating = floating;
	c.floatingness = floatingness;
	return c;
}

static void
geom_docked(void)
{
	struct mak4_panel_geometry g, second;

	check_section("Docked top panel");
	g = mak4_panel_layout(make_panel(48, 0, 1.0), geom_screen, 0,
	    oxygen_margins, 0);
	check_that(rect_same(g.window, (struct mak4_panel_rect){0, 0, 1440, 48}) &&
	    rect_same(g.frame, (struct mak4_panel_rect){0, 0, 1440, 48}),
	    "window and frame fill the top edge");
	check_equal_ull(g.borders, MAK4_PANEL_BOTTOM,
	    "only the desktop-facing border is drawn");
	check_that(insets_same(g.content, (struct mak4_panel_insets){10, 6, 10, 6}),
	    "48 pt insets: fixed margin + smallSpacing along, fixed margin across");
	check_that(insets_same(mak4_panel_layout(make_panel(24, 0, 1.0),
	    geom_screen, 0, oxygen_margins, 0).content,
	    (struct mak4_panel_insets){1, 1, 1, 1}),
	    "24 pt insets: spacingAtMinSize (24 - 22) / 2 = 1 limits all four");
	check_equal_ll(mak4_panel_layout(make_panel(10, 0, 1.0),
	    geom_screen, 0, oxygen_margins, 0).window.h, 20,
	    "thickness has KDE's 20 pt minimum");
	check_equal_ll(mak4_panel_layout(make_panel(1000, 0, 1.0),
	    geom_screen, 0, oxygen_margins, 0).window.h, 450,
	    "thickness has KDE's half-screen maximum");
	second = mak4_panel_layout(make_panel(48, 0, 1.0),
	    (struct mak4_panel_rect){1440, -200, 1920, 1080}, 0,
	    oxygen_margins, 0);
	check_that(rect_same(second.window,
	    (struct mak4_panel_rect){1440, -200, 1920, 48}),
	    "another display uses its own origin and width");
}

static void
geom_floating(void)
{
	struct mak4_panel_geometry g;
	struct mak4_panel_motion motion = {1, 1, 0};
	int coherent = 1;

	check_section("Floating and the docking animation");
	g = mak4_panel_layout(make_panel(48, 1, 1.0), geom_screen, 0,
	    oxygen_margins, 0);
	check_that(rect_same(g.window, (struct mak4_panel_rect){0, 0, 1440, 64}) &&
	    rect_same(g.frame, (struct mak4_panel_rect){8, 8, 1424, 48}),
	    "settled floating panel has an 8 pt gap on every side");
	check_equal_ull(g.borders, MAK4_PANEL_ALL_BORDERS,
	    "a floating frame touches no screen edge, so it keeps every border");
	check_that(insets_same(g.content, (struct mak4_panel_insets){18, 14, 18, 14}),
	    "floating insets are the docked insets plus the gap");

	for (int step = 0; step <= 100; step++) {
		double f = step / 100.0;
		int gap = (int)llround(8.0 * f);
		struct mak4_panel_geometry a = mak4_panel_layout(
		    make_panel(48, 1, f), geom_screen, 0, oxygen_margins, 0);
		coherent &= rect_same(a.frame,
		    (struct mak4_panel_rect){gap, gap, 1440 - 2 * gap, 48}) &&
		    a.window.h == 48 + 2 * gap;
		coherent &= a.borders == (gap ? MAK4_PANEL_ALL_BORDERS :
		    MAK4_PANEL_BOTTOM);
	}
	check_that(coherent,
	    "for floatingness 0..1: gap = round(8f), body stays 48 pt, borders switch only at gap 0");

	mak4_panel_motion_retarget(&motion, 1, 1.0);
	check_that(fabs(mak4_panel_motion_value(motion, 1.1) - (1.0 - 0.125)) < 1e-9,
	    "docking halfway: 1 - 0.5^3 = 0.875");
	mak4_panel_motion_retarget(&motion, 0, 1.1);
	check_that(fabs(mak4_panel_motion_value(motion, 1.1) - 0.875) < 1e-9,
	    "reversing starts from the current floatingness");
	check_that(fabs(mak4_panel_motion_value(motion, 1.2) -
	    (0.875 + 0.125 * 0.875)) < 1e-9,
	    "floating halfway from 0.875: OutCubic 0.875 of the rest");
	check_that(mak4_panel_motion_value(motion, 1.4) == 1.0 &&
	    !mak4_panel_motion_active(motion, 1.4),
	    "the animation stops at its endpoint");
}

static void
geom_shadows(void)
{
	const struct mak4_panel_size tiles[8] = {
		{30, 16}, {16, 16}, {16, 30}, {16, 16},
		{30, 16}, {16, 16}, {16, 30}, {16, 16}
	};
	const struct mak4_panel_insets hints = {8, 8, 8, 8};
	struct mak4_panel_shadow s;
	int drawn = 0;

	check_section("KWin shadow with Oxygen tiles (16 pt deep, 8 pt hint margins)");
	s = mak4_panel_shadow_layout(mak4_panel_layout(make_panel(24, 0, 1.0),
	    geom_screen, 0, oxygen_margins, 0), tiles, hints);
	check_that(insets_same(s.padding, (struct mak4_panel_insets){0, 0, 0, 8}),
	    "docked: padding only below");
	check_that(rectf_near(s.tiles[MAK4_SHADOW_BOTTOM].dest,
	    (struct mak4_panel_rectf){0, 16, 1440, 16}) &&
	    rectf_near(s.tiles[MAK4_SHADOW_BOTTOM].crop,
	    (struct mak4_panel_rectf){0, 0, 30, 16}),
	    "docked: one stretched bottom tile, half under the panel");
	for (size_t i = 0; i < 8; i++)
		drawn += (s.tiles[i].dest.w > 0 && s.tiles[i].dest.h > 0);
	check_equal_ll(drawn, 1, "docked: no corners or other edges");

	s = mak4_panel_shadow_layout(mak4_panel_layout(make_panel(24, 1, 1.0),
	    geom_screen, 0, oxygen_margins, 0), tiles, hints);
	check_that(insets_same(s.padding, (struct mak4_panel_insets){0, 0, 0, 0}),
	    "floating: the 8 pt gap absorbs the hint margin");
	check_that(rectf_near(s.tiles[MAK4_SHADOW_TOP_LEFT].dest,
	    (struct mak4_panel_rectf){0, 0, 16, 16}) &&
	    rectf_near(s.tiles[MAK4_SHADOW_BOTTOM_RIGHT].dest,
	    (struct mak4_panel_rectf){1424, 24, 16, 16}),
	    "floating: corners sit at the window corners");
	check_that(rectf_near(s.tiles[MAK4_SHADOW_TOP].dest,
	    (struct mak4_panel_rectf){16, 0, 1408, 16}) &&
	    rectf_near(s.tiles[MAK4_SHADOW_LEFT].dest,
	    (struct mak4_panel_rectf){0, 16, 16, 8}),
	    "floating: edges fill between the corners");

	s = mak4_panel_shadow_layout(mak4_panel_layout(make_panel(20, 1, 1.0),
	    geom_screen, 0, oxygen_margins, 0), tiles, hints);
	check_that(rectf_near(s.tiles[MAK4_SHADOW_TOP_LEFT].dest,
	    (struct mak4_panel_rectf){0, 0, 16, 16}) &&
	    rectf_near(s.tiles[MAK4_SHADOW_BOTTOM_LEFT].dest,
	    (struct mak4_panel_rectf){0, 20, 16, 16}),
	    "a 36 pt floating window: top and bottom corners just meet");
}

static void
geom_popups(void)
{
	struct mak4_panel_config c = make_panel(48, 0, 1.0);
	struct mak4_panel_geometry g;

	check_section("Popup edge");
	check_equal_ll((long long)mak4_panel_geometry_popup_edge(c.location,
	    mak4_panel_layout(c, geom_screen, 0, oxygen_margins, 0), 0), 48,
	    "a docked panel's popups meet its window edge");
	c = make_panel(48, 1, 1.0);
	g = mak4_panel_layout(c, geom_screen, 0, oxygen_margins, 0);
	check_equal_ll((long long)mak4_panel_geometry_popup_edge(c.location, g, 1),
	    58, "floating applets: largeSpacing beyond the applet area");
	check_equal_ll((long long)mak4_panel_geometry_popup_edge(c.location, g, 0),
	    64, "a floating panel without floating applets: its window edge");
	c.location = MAK4_PANEL_LOCATION_BOTTOM;
	g = mak4_panel_layout(c, geom_screen, 0, oxygen_margins, 0);
	check_equal_ll((long long)mak4_panel_geometry_popup_edge(c.location, g, 1),
	    900 - 64 + 14 - 8, "bottom panel: above the applet area");
	check_equal_ll((long long)mak4_panel_geometry_popup_edge(c.location, g, 0),
	    900 - 64, "bottom panel: its window edge");
}

struct colour {
	unsigned char r, g, b, a;
};

static const struct colour CENTER = {0, 0, 255, 255};
static const struct colour EDGE = {255, 0, 0, 255};
static const struct colour CORNER = {255, 255, 0, 255};
static const struct colour MASK = {255, 255, 255, 255};

static int
is_corner(const char *part)
{
	return !strcmp(part, "topleft") || !strcmp(part, "topright") ||
	    !strcmp(part, "bottomleft") || !strcmp(part, "bottomright");
}

static void
mkdir_p(const char *path)
{
	char buf[1024];

	snprintf(buf, sizeof(buf), "%s", path);
	for (char *p = buf + 1; *p; p++) {
		if (*p == '/') {
			*p = '\0';
			mkdir(buf, 0755);
			*p = '/';
		}
	}
	mkdir(buf, 0755);
}

static void
rm_rf(const char *dir)
{
	char cmd[1200];
	snprintf(cmd, sizeof(cmd), "rm -rf '%s'", dir);
	(void)system(cmd);
}

static void
write_solid(const char *file, double w, double h, struct colour c)
{
	CGContextRef ctx = mak4_frame_context((size_t)(w * 2.0), (size_t)(h * 2.0));
	CGImageRef img;
	char err[256] = "";

	CGContextSetRGBFillColor(ctx, c.r / 255.0, c.g / 255.0, c.b / 255.0,
	    c.a / 255.0);
	CGContextFillRect(ctx, CGRectMake(0, 0, w * 2.0, h * 2.0));
	img = CGBitmapContextCreateImage(ctx);
	CGContextRelease(ctx);
	if (!mak4_frame_save_png(img, file, err, sizeof(err))) {
		fprintf(stderr, "save_png failed: %s\n", err);
		exit(1);
	}
	CGImageRelease(img);
}

static void
write_assets(const char *dir, const char *skip)
{
	static const char *const prefixes[] = {"north", "mask-north"};
	static const char *const parts[] = {
		"center", "top", "bottom", "left", "right",
		"topleft", "topright", "bottomleft", "bottomright"
	};
	char path[1024];
	FILE *m;

	mkdir_p(dir);
	snprintf(path, sizeof(path), "%s/pieces.tsv", dir);
	m = fopen(path, "wb");
	if (!m)
		exit(1);
	fprintf(m, "frame\tnorth\t1\nmargins\tnorth\t6\t5\t4\t3\n");
	for (size_t pi = 0; pi < 2; pi++) {
		for (size_t ki = 0; ki < 9; ki++) {
			const char *prefix = prefixes[pi];
			const char *part = parts[ki];
			char name[64];
			double w = (!strcmp(part, "center") ||
			    !strcmp(part, "top") || !strcmp(part, "bottom")) ? 5 : 7;
			double h = (!strcmp(part, "center") ||
			    !strcmp(part, "left") || !strcmp(part, "right")) ? 5 : 7;
			struct colour c = pi == 1 ? MASK :
			    !strcmp(part, "center") ? CENTER :
			    is_corner(part) ? CORNER : EDGE;

			snprintf(name, sizeof(name), "%s-%s", prefix, part);
			if (skip && !strcmp(name, skip))
				continue;
			snprintf(path, sizeof(path), "%s/%s.png", dir, name);
			write_solid(path, w, h, c);
			fprintf(m, "%s\t%g\t%g\n", name, w, h);
		}
	}
	fclose(m);
}

static struct colour
pixel_at(CGImageRef img, double scale, double x, double y)
{
	size_t w = 0, h = 0, i;
	unsigned char *px = mak4_image_pixels(img, &w, &h);
	struct colour c;

	if (!px)
		exit(1);
	i = ((size_t)(y * scale) * w + (size_t)(x * scale)) * 4;
	c = (struct colour){px[i], px[i + 1], px[i + 2], px[i + 3]};
	free(px);
	return c;
}

static int
colour_is(struct colour a, struct colour b)
{
	return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

static CGImageRef
must_image(const char *dir, unsigned borders, double w, double h, double s)
{
	char err[512] = "";
	CGImageRef img = mak4_panel_image(dir, "top", borders, w, h, s, err,
	    sizeof(err));

	if (!img || err[0]) {
		fprintf(stderr, "panel render failed: %s\n", err);
		exit(1);
	}
	return img;
}

static int
refused(const char *dir, const char *location, unsigned borders, double w,
    double h, double s, char *message, size_t cap)
{
	char buf[512] = "";
	CGImageRef img = mak4_panel_image(dir, location, borders, w, h, s, buf,
	    sizeof(buf));

	if (img)
		CGImageRelease(img);
	if (message && cap)
		snprintf(message, cap, "%s", buf);
	return !img && buf[0];
}

static void
render_run(void)
{
	char root[256], dir[512], retry[512], broken[512], err[512] = "";
	struct mak4_frame_assets *north;
	const struct mak4_frame_piece *mask_center;
	static const char *const parts[] = {
		"center", "top", "bottom", "left", "right",
		"topleft", "topright", "bottomleft", "bottomright"
	};
	int loaded = 0;

	snprintf(root, sizeof(root), "/tmp/mak4-menu-panel-%d", getpid());
	rm_rf(root);
	snprintf(dir, sizeof(dir), "%s/oxygen", root);
	write_assets(dir, "mask-north-bottomright");

	check_section("Oxygen renderer: borders and pixels");
	north = mak4_frame_assets_open_side(dir, "north", err, sizeof(err));
	if (!north) {
		fprintf(stderr, "open_side failed: %s\n", err);
		exit(1);
	}
	for (size_t i = 0; i < 9; i++) {
		char name[64];
		snprintf(name, sizeof(name), "north-%s", parts[i]);
		if (mak4_frame_assets_find(north, name))
			loaded++;
		snprintf(name, sizeof(name), "mask-north-%s", parts[i]);
		if (mak4_frame_assets_find(north, name))
			loaded++;
	}
	mask_center = mak4_frame_assets_find(north, "mask-north-center");
	check_that(loaded == 17 && mask_center && mask_center->solid &&
	    !mask_center->image,
	    "17 pieces load; a solid mask centre keeps only its colour");
	mak4_frame_assets_close(north);

	{
		int docked = 1, complete = 1, sized = 1;
		const double heights[] = {24.0, 48.0};
		const double scales[] = {1.0, 2.0};
		for (size_t hi = 0; hi < 2; hi++) {
			for (size_t si = 0; si < 2; si++) {
				double h = heights[hi], s = scales[si];
				CGImageRef d = must_image(dir, MAK4_PANEL_BOTTOM,
				    300, h, s);
				CGImageRef f;

				sized &= (CGImageGetWidth(d) == (size_t)(300 * s) &&
				    CGImageGetHeight(d) == (size_t)(h * s));
				docked &= colour_is(pixel_at(d, s, 1, 1), CENTER) &&
				    colour_is(pixel_at(d, s, 150, h - 1), EDGE) &&
				    colour_is(pixel_at(d, s, 1, h - 1), EDGE) &&
				    colour_is(pixel_at(d, s, 150, h - 8), CENTER);
				CGImageRelease(d);

				f = must_image(dir, MAK4_PANEL_ALL_BORDERS,
				    300, h, s);
				complete &= colour_is(pixel_at(f, s, 1, 1), CORNER) &&
				    colour_is(pixel_at(f, s, 298, h - 1), CORNER) &&
				    colour_is(pixel_at(f, s, 150, 1), EDGE) &&
				    colour_is(pixel_at(f, s, 1, h / 2), EDGE) &&
				    colour_is(pixel_at(f, s, 150, h / 2), CENTER);
				CGImageRelease(f);
			}
		}
		check_that(sized, "image is width x scale by height x scale pixels");
		check_that(docked, "docked: a full-width 7 pt bottom border, no corners (24/48 pt, 1x/2x)");
		check_that(complete, "floating: four corners, four edges and the centre (24/48 pt, 1x/2x)");
	}

	check_section("Oxygen renderer: cache");
	{
		CGImageRef a, b, c, e, d, f, g;
		mak4_panel_cache_clear();
		a = must_image(dir, MAK4_PANEL_BOTTOM, 400, 24, 2);
		b = must_image(dir, MAK4_PANEL_BOTTOM, 400, 24, 2);
		check_that(a == b, "an identical request returns the cached image");
		c = must_image(dir, MAK4_PANEL_ALL_BORDERS, 400, 24, 2);
		e = must_image(dir, MAK4_PANEL_BOTTOM, 400, 24, 1);
		check_that(c != a && e != a,
		    "different borders or scale render separately");
		d = must_image(dir, MAK4_PANEL_BOTTOM | 16, 400, 24, 2);
		check_that(d == a, "unknown border bits do not split the cache");
		CGImageRelease(b);
		CGImageRelease(c);
		CGImageRelease(d);
		CGImageRelease(e);
		for (int w = 401; w <= 464; w++)
			CGImageRelease(must_image(dir, MAK4_PANEL_BOTTOM, w, 24, 2));
		f = must_image(dir, MAK4_PANEL_BOTTOM, 400, 24, 2);
		check_that(f != a && colour_is(pixel_at(a, 2, 1, 23), EDGE),
		    "after eviction the request re-renders; the held image stays intact");
		mak4_panel_cache_clear();
		check_that(colour_is(pixel_at(f, 2, 1, 1), CENTER) &&
		    colour_is(pixel_at(a, 2, 1, 23), EDGE),
		    "clear() leaves images held by callers valid");
		g = must_image(dir, MAK4_PANEL_BOTTOM, 400, 24, 2);
		check_that(g != f, "after clear() nothing stale is returned");
		CGImageRelease(a);
		CGImageRelease(f);
		CGImageRelease(g);
	}

	check_section("Resizable mask cache recovery");
	{
		char mask_err[512] = "";
		CGImageRef failed_mask, full_mask, small_mask, same_mask;

		snprintf(retry, sizeof(retry), "%s/retry", root);
		failed_mask = mak4_panel_stretch_mask(retry, "top",
		    MAK4_PANEL_ALL_BORDERS, 400, 24, 2, mask_err, sizeof(mask_err));
		check_that(!failed_mask && mask_err[0],
		    "a missing mask asset set fails without committing an image");
		write_assets(retry, NULL);
		mask_err[0] = '\0';
		full_mask = mak4_panel_mask(retry, "top",
		    MAK4_PANEL_ALL_BORDERS, 400, 24, 2, mask_err, sizeof(mask_err));
		small_mask = mak4_panel_stretch_mask(retry, "top",
		    MAK4_PANEL_ALL_BORDERS, 400, 24, 2, mask_err, sizeof(mask_err));
		same_mask = mak4_panel_stretch_mask(retry, "top",
		    MAK4_PANEL_ALL_BORDERS, 400, 24, 2, mask_err, sizeof(mask_err));
		check_that(full_mask && small_mask && !mask_err[0] &&
		    CGImageGetWidth(small_mask) < CGImageGetWidth(full_mask),
		    "later valid assets recover with separate full and compact mask entries");
		check_that(same_mask == small_mask,
		    "unchanged mask requests retain the compact cached image");
		mak4_panel_cache_clear();
		check_that(CGImageGetHeight(small_mask) == 48,
		    "clearing leaves a consumer's compact mask valid");
		CGImageRelease(full_mask);
		CGImageRelease(small_mask);
		CGImageRelease(same_mask);
	}

	check_section("Oxygen renderer: margins and invalid input");
	{
		double m[4] = {0};
		char merr[512] = "", missing[512], message[512] = "";

		check_that(mak4_panel_margins_err(dir, "top", m, merr, sizeof(merr)) &&
		    m[0] == 6 && m[1] == 5 && m[2] == 4 && m[3] == 3 && !merr[0],
		    "fixed margins come from the manifest");
		check_that(refused(dir, "top", MAK4_PANEL_BOTTOM, 0, 24, 2, NULL, 0),
		    "zero width is refused");
		check_that(refused(dir, "top", MAK4_PANEL_BOTTOM, 300, 24, 3, NULL, 0),
		    "scale 3 is refused");
		check_that(refused(dir, "top", MAK4_PANEL_ALL_BORDERS, 300, 10, 2, NULL, 0),
		    "a complete frame thinner than its corners is refused");
		check_that(refused(dir, "left", MAK4_PANEL_BOTTOM, 300, 24, 2, NULL, 0),
		    "an unknown location is refused");
		snprintf(missing, sizeof(missing), "%s/missing", root);
		check_that(refused(missing, "top", MAK4_PANEL_BOTTOM, 300, 24, 2, NULL, 0),
		    "a missing asset directory is refused");
		snprintf(broken, sizeof(broken), "%s/broken", root);
		write_assets(broken, "north-bottom");
		check_that(refused(broken, "top", MAK4_PANEL_BOTTOM, 300, 24, 2,
		    message, sizeof(message)) && strstr(message, "north-bottom") != NULL,
		    "a missing required piece is named in the error");
		mak4_panel_cache_clear();
		rm_rf(root);
	}
}

int
main(void)
{
	geom_popups();
	geom_docked();
	geom_floating();
	geom_shadows();
	render_run();
	return check_finish("Panel");
}
