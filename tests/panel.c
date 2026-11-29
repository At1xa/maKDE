#include "helpers.h"
#include <CoreGraphics/CoreGraphics.h>
#include <math.h>
#include "../src/dock/frame.h"
#include "../src/image.h"
#include "../src/menubar/panel-geometry.h"
#include "../src/menubar/panel-image.h"
#include "check.h"

static int rect_same(struct mak4_panel_rect a, struct mak4_panel_rect b) { return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h; }
static int insets_same(struct mak4_panel_insets a, struct mak4_panel_insets b) { return a.left == b.left && a.top == b.top && a.right == b.right && a.bottom == b.bottom; }
static int rectf_near(struct mak4_panel_rectf a, struct mak4_panel_rectf b) {
	return fabs(a.x - b.x) < 1e-9 && fabs(a.y - b.y) < 1e-9 && fabs(a.w - b.w) < 1e-9 && fabs(a.h - b.h) < 1e-9;
}

static const struct mak4_panel_rect geom_screen = {0, 0, 1440, 900};
static const struct mak4_panel_insets oxygen_margins = {6, 6, 6, 6};
static struct mak4_panel_config make_panel(int thickness, int floating, double floatingness) {
	struct mak4_panel_config c = mak4_panel_default_config;
	c.thickness = thickness; c.floating = floating; c.floatingness = floatingness; return c;
}
static struct mak4_panel_geometry panel_layout(int t, int fl, double f) {
	return mak4_panel_layout(make_panel(t, fl, f), geom_screen, 0, oxygen_margins, 0);
}

static void geom_docked(void) {
	struct mak4_panel_geometry g = panel_layout(48, 0, 1.0), second;
	check_section("Docked top panel");
	check_that(rect_same(g.window, (struct mak4_panel_rect){0, 0, 1440, 48}) && rect_same(g.frame, (struct mak4_panel_rect){0, 0, 1440, 48}), "window and frame fill the top edge");
	check_equal_ull(g.borders, MAK4_PANEL_BOTTOM, "only the desktop-facing border is drawn");
	check_that(insets_same(g.content, (struct mak4_panel_insets){10, 6, 10, 6}), "48 pt insets: fixed margin + smallSpacing along, fixed margin across");
	check_that(insets_same(panel_layout(24, 0, 1.0).content, (struct mak4_panel_insets){1, 1, 1, 1}), "24 pt insets: spacingAtMinSize (24 - 22) / 2 = 1 limits all four");
	check_equal_ll(panel_layout(10, 0, 1.0).window.h, 20, "thickness has KDE's 20 pt minimum");
	check_equal_ll(panel_layout(1000, 0, 1.0).window.h, 450, "thickness has KDE's half-screen maximum");
	second = mak4_panel_layout(make_panel(48, 0, 1.0), (struct mak4_panel_rect){1440, -200, 1920, 1080}, 0, oxygen_margins, 0);
	check_that(rect_same(second.window, (struct mak4_panel_rect){1440, -200, 1920, 48}), "another display uses its own origin and width");
}

static void geom_floating(void) {
	struct mak4_panel_geometry g = panel_layout(48, 1, 1.0);
	struct mak4_panel_motion motion = {1, 1, 0}; int coherent = 1;
	check_section("Floating and the docking animation");
	check_that(rect_same(g.window, (struct mak4_panel_rect){0, 0, 1440, 64}) && rect_same(g.frame, (struct mak4_panel_rect){8, 8, 1424, 48}),
	    "settled floating panel has an 8 pt gap on every side");
	check_equal_ull(g.borders, MAK4_PANEL_ALL_BORDERS, "a floating frame touches no screen edge, so it keeps every border");
	check_that(insets_same(g.content, (struct mak4_panel_insets){18, 14, 18, 14}), "floating insets are the docked insets plus the gap");
	for (int step = 0; step <= 100; step++) {
		double f = step / 100.0; int gap = (int)llround(8.0 * f);
		struct mak4_panel_geometry a = panel_layout(48, 1, f);
		coherent &= rect_same(a.frame, (struct mak4_panel_rect){gap, gap, 1440 - 2 * gap, 48}) &&
		    a.window.h == 48 + 2 * gap && a.borders == (gap ? MAK4_PANEL_ALL_BORDERS : MAK4_PANEL_BOTTOM);
	}
	check_that(coherent, "for floatingness 0..1: gap = round(8f), body stays 48 pt, borders switch only at gap 0");
	mak4_panel_motion_retarget(&motion, 1, 1.0);
	check_that(fabs(mak4_panel_motion_value(motion, 1.1) - (1.0 - 0.125)) < 1e-9, "docking halfway: 1 - 0.5^3 = 0.875");
	mak4_panel_motion_retarget(&motion, 0, 1.1);
	check_that(fabs(mak4_panel_motion_value(motion, 1.1) - 0.875) < 1e-9, "reversing starts from the current floatingness");
	check_that(fabs(mak4_panel_motion_value(motion, 1.2) - (0.875 + 0.125 * 0.875)) < 1e-9, "floating halfway from 0.875: OutCubic 0.875 of the rest");
	check_that(mak4_panel_motion_value(motion, 1.4) == 1.0 && !mak4_panel_motion_active(motion, 1.4), "the animation stops at its endpoint");

	{
		static const double fracs[] = {
		    0.15, 0.25, 0.37, 0.5, 0.73, 0.9};
		struct mak4_panel_geometry g0 = panel_layout(48, 1, 0.0);
		struct mak4_panel_geometry g1 = panel_layout(48, 1, 1.0);
		struct mak4_panel_continuous c0 =
		    mak4_panel_layout_continuous(make_panel(48, 1, 0.0),
			geom_screen, 0, oxygen_margins, 0);
		struct mak4_panel_continuous c1 =
		    mak4_panel_layout_continuous(make_panel(48, 1, 1.0),
			geom_screen, 0, oxygen_margins, 0);
		double prev = 0.0;
		int smooth = 1;
		size_t fi;

		check_that(
		    c0.window.w == g0.window.w &&
		    c0.window.h == g0.window.h &&
		    c0.frame.x == g0.frame.x && c0.frame.w == g0.frame.w &&
		    c0.borders == g0.borders &&
		    c1.window.w == g1.window.w &&
		    c1.window.h == g1.window.h &&
		    c1.frame.x == g1.frame.x && c1.frame.w == g1.frame.w &&
		    c1.borders == g1.borders,
		    "continuous layout matches endpoints 0 and 1");
		for (fi = 0; fi < TEST_LEN(fracs); fi++) {
			double gap = 8.0 * fracs[fi];
			struct mak4_panel_continuous c =
			    mak4_panel_layout_continuous(
				make_panel(48, 1, fracs[fi]), geom_screen, 0,
				oxygen_margins, 0);
			smooth &= fabs(c.frame.x - gap) < 1e-9 &&
			    fabs(c.frame.y - gap) < 1e-9 &&
			    fabs(c.frame.w - (1440.0 - 2.0 * gap)) < 1e-9 &&
			    c.frame.h == 48.0 &&
			    fabs(c.window.h - (48.0 + 2.0 * gap)) < 1e-9 &&
			    c.borders == MAK4_PANEL_ALL_BORDERS &&
			    c.frame.x > prev;
			prev = c.frame.x;
		}
		check_that(smooth,
		    "continuous layout interpolates sub-pixel geometry");
	}
}

static void geom_shadows(void) {
	const struct mak4_panel_size tiles[8] = {{30, 16}, {16, 16}, {16, 30}, {16, 16}, {30, 16}, {16, 16}, {16, 30}, {16, 16}};
	const struct mak4_panel_insets hints = {8, 8, 8, 8};
	struct mak4_panel_shadow s = mak4_panel_shadow_layout(panel_layout(24, 0, 1.0), tiles, hints); int drawn = 0;
	check_section("KWin shadow with Oxygen tiles (16 pt deep, 8 pt hint margins)");
	check_that(insets_same(s.padding, (struct mak4_panel_insets){0, 0, 0, 8}), "docked: padding only below");
	check_that(rectf_near(s.tiles[MAK4_SHADOW_BOTTOM].dest, (struct mak4_panel_rectf){0, 16, 1440, 16}) &&
	    rectf_near(s.tiles[MAK4_SHADOW_BOTTOM].crop, (struct mak4_panel_rectf){0, 0, 30, 16}), "docked: one stretched bottom tile, half under the panel");
	for (size_t i = 0; i < 8; i++) drawn += (s.tiles[i].dest.w > 0 && s.tiles[i].dest.h > 0);
	check_equal_ll(drawn, 1, "docked: no corners or other edges");
	s = mak4_panel_shadow_layout(panel_layout(24, 1, 1.0), tiles, hints);
	check_that(insets_same(s.padding, (struct mak4_panel_insets){0, 0, 0, 0}), "floating: the 8 pt gap absorbs the hint margin");
	check_that(rectf_near(s.tiles[MAK4_SHADOW_TOP_LEFT].dest, (struct mak4_panel_rectf){0, 0, 16, 16}) &&
	    rectf_near(s.tiles[MAK4_SHADOW_BOTTOM_RIGHT].dest, (struct mak4_panel_rectf){1424, 24, 16, 16}), "floating: corners sit at the window corners");
	check_that(rectf_near(s.tiles[MAK4_SHADOW_TOP].dest, (struct mak4_panel_rectf){16, 0, 1408, 16}) &&
	    rectf_near(s.tiles[MAK4_SHADOW_LEFT].dest, (struct mak4_panel_rectf){0, 16, 16, 8}), "floating: edges fill between the corners");
	s = mak4_panel_shadow_layout(panel_layout(20, 1, 1.0), tiles, hints);
	check_that(rectf_near(s.tiles[MAK4_SHADOW_TOP_LEFT].dest, (struct mak4_panel_rectf){0, 0, 16, 16}) &&
	    rectf_near(s.tiles[MAK4_SHADOW_BOTTOM_LEFT].dest, (struct mak4_panel_rectf){0, 20, 16, 16}), "a 36 pt floating window: top and bottom corners just meet");
	{
		struct mak4_panel_continuous c0 =
		    mak4_panel_layout_continuous(make_panel(24, 1, 0.0),
			geom_screen, 0, oxygen_margins, 0);
		struct mak4_panel_continuous c1 =
		    mak4_panel_layout_continuous(make_panel(24, 1, 1.0),
			geom_screen, 0, oxygen_margins, 0);
		struct mak4_panel_continuous ch =
		    mak4_panel_layout_continuous(make_panel(24, 1, 0.5),
			geom_screen, 0, oxygen_margins, 0);
		struct mak4_panel_shadow d0 = mak4_panel_shadow_layout(
		    panel_layout(24, 1, 0.0), tiles, hints);
		struct mak4_panel_shadow d1 = mak4_panel_shadow_layout(
		    panel_layout(24, 1, 1.0), tiles, hints);
		struct mak4_panel_shadow cs0 =
		    mak4_panel_shadow_layout_continuous(c0, tiles, hints);
		struct mak4_panel_shadow cs1 =
		    mak4_panel_shadow_layout_continuous(c1, tiles, hints);
		struct mak4_panel_shadow csh =
		    mak4_panel_shadow_layout_continuous(ch, tiles, hints);
		int endMatch = insets_same(cs0.padding, d0.padding) &&
		    insets_same(cs1.padding, d1.padding);
		size_t ti;
		for (ti = 0; ti < 8; ti++)
			endMatch &= rectf_near(cs0.tiles[ti].dest,
			    d0.tiles[ti].dest) &&
			    rectf_near(cs1.tiles[ti].dest,
				d1.tiles[ti].dest);
		check_that(endMatch,
		    "continuous shadow matches discrete at endpoints");
		check_that(
		    rectf_near(csh.tiles[MAK4_SHADOW_TOP_LEFT].dest,
			(struct mak4_panel_rectf){-4, -4, 16, 16}) &&
		    rectf_near(csh.tiles[MAK4_SHADOW_BOTTOM_RIGHT].dest,
			(struct mak4_panel_rectf){1428, 20, 16, 16}),
		    "continuous shadow interpolates half-floating coords");
	}
}

static void geom_popups(void) {
	struct mak4_panel_config c = make_panel(48, 0, 1.0); struct mak4_panel_geometry g;
	check_section("Popup edge");
	check_equal_ll((long long)mak4_panel_geometry_popup_edge(c.location, panel_layout(48, 0, 1.0), 0), 48, "a docked panel's popups meet its window edge");
	c = make_panel(48, 1, 1.0); g = panel_layout(48, 1, 1.0);
	check_equal_ll((long long)mak4_panel_geometry_popup_edge(c.location, g, 1), 58, "floating applets: largeSpacing beyond the applet area");
	check_equal_ll((long long)mak4_panel_geometry_popup_edge(c.location, g, 0), 64, "a floating panel without floating applets: its window edge");
	c.location = MAK4_PANEL_LOCATION_BOTTOM; g = mak4_panel_layout(c, geom_screen, 0, oxygen_margins, 0);
	check_equal_ll((long long)mak4_panel_geometry_popup_edge(c.location, g, 1), 900 - 64 + 14 - 8, "bottom panel: above the applet area");
	check_equal_ll((long long)mak4_panel_geometry_popup_edge(c.location, g, 0), 900 - 64, "bottom panel: its window edge");
}

struct colour { unsigned char r, g, b, a; };
static const struct colour CENTER = {0, 0, 255, 255}, EDGE = {255, 0, 0, 255}, CORNER = {255, 255, 0, 255}, MASK = {255, 255, 255, 255};
static const char *const k_parts[] = {"center", "top", "bottom", "left", "right", "topleft", "topright", "bottomleft", "bottomright"};
static int is_corner(const char *p) { return !strcmp(p, "topleft") || !strcmp(p, "topright") || !strcmp(p, "bottomleft") || !strcmp(p, "bottomright"); }
static int colour_is(struct colour a, struct colour b) { return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a; }

static void write_assets(const char *dir, const char *skip) {
	static const char *const prefixes[] = {"north", "mask-north"};
	char path[1024], err[256] = ""; FILE *m;
	test_mkdir_p(dir); snprintf(path, sizeof(path), "%s/pieces.tsv", dir);
	CHECK((m = fopen(path, "wb")) != NULL);
	fprintf(m, "frame\tnorth\t1\nmargins\tnorth\t6\t5\t4\t3\n");
	for (size_t pi = 0; pi < 2; pi++) for (size_t ki = 0; ki < 9; ki++) {
		const char *part = k_parts[ki]; char name[64];
		double w = (!strcmp(part, "center") || !strcmp(part, "top") || !strcmp(part, "bottom")) ? 5 : 7;
		double h = (!strcmp(part, "center") || !strcmp(part, "left") || !strcmp(part, "right")) ? 5 : 7;
		struct colour c = pi == 1 ? MASK : !strcmp(part, "center") ? CENTER : is_corner(part) ? CORNER : EDGE;
		snprintf(name, sizeof(name), "%s-%s", prefixes[pi], part);
		if (skip && !strcmp(name, skip)) continue;
		snprintf(path, sizeof(path), "%s/%s.png", dir, name);
		CGContextRef ctx = mak4_frame_context((size_t)(w * 2.0), (size_t)(h * 2.0));
		CGContextSetRGBFillColor(ctx, c.r / 255.0, c.g / 255.0, c.b / 255.0, c.a / 255.0);
		CGContextFillRect(ctx, CGRectMake(0, 0, w * 2.0, h * 2.0));
		CGImageRef img = CGBitmapContextCreateImage(ctx); CGContextRelease(ctx);
		CHECK(mak4_frame_save_png(img, path, err, sizeof(err))); CGImageRelease(img);
		fprintf(m, "%s\t%g\t%g\n", name, w, h);
	}
	fclose(m);
}

static struct colour pixel_at(CGImageRef img, double scale, double x, double y) {
	size_t w = 0, h = 0, i; unsigned char *px = mak4_image_pixels(img, &w, &h); CHECK(px != NULL);
	i = ((size_t)(y * scale) * w + (size_t)(x * scale)) * 4;
	struct colour c = {px[i], px[i + 1], px[i + 2], px[i + 3]}; free(px); return c;
}
static CGImageRef must_image(const char *dir, unsigned borders, double w, double h, double s) {
	char err[512] = ""; CGImageRef img = mak4_panel_image(dir, "top", borders, w, h, s, err, sizeof(err));
	if (!img || err[0]) { fprintf(stderr, "panel render failed: %s\n", err); exit(1); }
	return img;
}
static int refused(const char *dir, const char *loc, unsigned borders, double w, double h, double s, char *msg, size_t cap) {
	char buf[512] = ""; CGImageRef img = mak4_panel_image(dir, loc, borders, w, h, s, buf, sizeof(buf));
	if (img) CGImageRelease(img);
	if (msg && cap) snprintf(msg, cap, "%s", buf);
	return !img && buf[0];
}

static void render_run(void) {
	char root[PATH_MAX], dir[512], retry[512], broken[512], missing[512], err[512] = ""; int loaded = 0;
	test_mkdtemp(root, sizeof(root), "mak4-menu-panel"); snprintf(dir, sizeof(dir), "%s/oxygen", root);
	write_assets(dir, "mask-north-bottomright");
	check_section("Oxygen renderer: borders and pixels");
	struct mak4_frame_assets *north = mak4_frame_assets_open_side(dir, "north", err, sizeof(err)); CHECK(north != NULL);
	for (size_t i = 0; i < 9; i++) {
		char name[64];
		snprintf(name, sizeof(name), "north-%s", k_parts[i]); loaded += mak4_frame_assets_find(north, name) != NULL;
		snprintf(name, sizeof(name), "mask-north-%s", k_parts[i]); loaded += mak4_frame_assets_find(north, name) != NULL;
	}
	const struct mak4_frame_piece *mask_center = mak4_frame_assets_find(north, "mask-north-center");
	check_that(loaded == 17 && mask_center && mask_center->solid && !mask_center->image, "17 pieces load; a solid mask centre keeps only its colour");
	mak4_frame_assets_close(north);

	int docked = 1, complete = 1, sized = 1; const double heights[] = {24.0, 48.0}, scales[] = {1.0, 2.0};
	for (size_t hi = 0; hi < 2; hi++) for (size_t si = 0; si < 2; si++) {
		double h = heights[hi], s = scales[si];
		CGImageRef d = must_image(dir, MAK4_PANEL_BOTTOM, 300, h, s), f = must_image(dir, MAK4_PANEL_ALL_BORDERS, 300, h, s);
		sized &= (CGImageGetWidth(d) == (size_t)(300 * s) && CGImageGetHeight(d) == (size_t)(h * s));
		docked &= colour_is(pixel_at(d, s, 1, 1), CENTER) && colour_is(pixel_at(d, s, 150, h - 1), EDGE) &&
		    colour_is(pixel_at(d, s, 1, h - 1), EDGE) && colour_is(pixel_at(d, s, 150, h - 8), CENTER);
		complete &= colour_is(pixel_at(f, s, 1, 1), CORNER) && colour_is(pixel_at(f, s, 298, h - 1), CORNER) &&
		    colour_is(pixel_at(f, s, 150, 1), EDGE) && colour_is(pixel_at(f, s, 1, h / 2), EDGE) && colour_is(pixel_at(f, s, 150, h / 2), CENTER);
		CGImageRelease(d); CGImageRelease(f);
	}
	check_that(sized, "image is width x scale by height x scale pixels");
	check_that(docked, "docked: a full-width 7 pt bottom border, no corners (24/48 pt, 1x/2x)");
	check_that(complete, "floating: four corners, four edges and the centre (24/48 pt, 1x/2x)");

	check_section("Oxygen renderer: cache");
	mak4_panel_cache_clear();
	CGImageRef a = must_image(dir, MAK4_PANEL_BOTTOM, 400, 24, 2), b = must_image(dir, MAK4_PANEL_BOTTOM, 400, 24, 2);
	check_that(a == b, "an identical request returns the cached image");
	CGImageRef c = must_image(dir, MAK4_PANEL_ALL_BORDERS, 400, 24, 2), e = must_image(dir, MAK4_PANEL_BOTTOM, 400, 24, 1);
	check_that(c != a && e != a, "different borders or scale render separately");
	CGImageRef d = must_image(dir, MAK4_PANEL_BOTTOM | 16, 400, 24, 2);
	check_that(d == a, "unknown border bits do not split the cache");
	CGImageRelease(b); CGImageRelease(c); CGImageRelease(d); CGImageRelease(e);
	for (int w = 401; w <= 464; w++) CGImageRelease(must_image(dir, MAK4_PANEL_BOTTOM, w, 24, 2));
	CGImageRef f = must_image(dir, MAK4_PANEL_BOTTOM, 400, 24, 2);
	check_that(f != a && colour_is(pixel_at(a, 2, 1, 23), EDGE), "after eviction the request re-renders; the held image stays intact");
	mak4_panel_cache_clear();
	check_that(colour_is(pixel_at(f, 2, 1, 1), CENTER) && colour_is(pixel_at(a, 2, 1, 23), EDGE), "clear() leaves images held by callers valid");
	CGImageRef g = must_image(dir, MAK4_PANEL_BOTTOM, 400, 24, 2);
	check_that(g != f, "after clear() nothing stale is returned");
	CGImageRelease(a); CGImageRelease(f); CGImageRelease(g);

	check_section("Resizable mask cache recovery");
	char mask_err[512] = ""; snprintf(retry, sizeof(retry), "%s/retry", root);
	check_that(!mak4_panel_stretch_mask(retry, "top", MAK4_PANEL_ALL_BORDERS, 400, 24, 2, mask_err, sizeof(mask_err)) && mask_err[0],
	    "a missing mask asset set fails without committing an image");
	write_assets(retry, NULL); mask_err[0] = '\0';
	CGImageRef full_mask = mak4_panel_mask(retry, "top", MAK4_PANEL_ALL_BORDERS, 400, 24, 2, mask_err, sizeof(mask_err));
	CGImageRef small_mask = mak4_panel_stretch_mask(retry, "top", MAK4_PANEL_ALL_BORDERS, 400, 24, 2, mask_err, sizeof(mask_err));
	CGImageRef same_mask = mak4_panel_stretch_mask(retry, "top", MAK4_PANEL_ALL_BORDERS, 400, 24, 2, mask_err, sizeof(mask_err));
	check_that(full_mask && small_mask && !mask_err[0] && CGImageGetWidth(small_mask) < CGImageGetWidth(full_mask),
	    "later valid assets recover with separate full and compact mask entries");
	check_that(same_mask == small_mask, "unchanged mask requests retain the compact cached image");
	mak4_panel_cache_clear();
	check_that(CGImageGetHeight(small_mask) == 48, "clearing leaves a consumer's compact mask valid");
	CGImageRelease(full_mask); CGImageRelease(small_mask); CGImageRelease(same_mask);

	check_section("Oxygen renderer: margins and invalid input");
	double m[4] = {0}; char merr[512] = "", message[512] = "";
	struct { const char *d, *loc; unsigned b; double w, h, s; const char *desc; } inv[] = {
		{dir, "top", MAK4_PANEL_BOTTOM, 0, 24, 2, "zero width is refused"},
		{dir, "top", MAK4_PANEL_BOTTOM, 300, 24, 3, "scale 3 is refused"},
		{dir, "top", MAK4_PANEL_ALL_BORDERS, 300, 10, 2, "a complete frame thinner than its corners is refused"},
		{dir, "left", MAK4_PANEL_BOTTOM, 300, 24, 2, "an unknown location is refused"},
		{missing, "top", MAK4_PANEL_BOTTOM, 300, 24, 2, "a missing asset directory is refused"},
	};
	check_that(mak4_panel_margins_err(dir, "top", m, merr, sizeof(merr)) && m[0] == 6 && m[1] == 5 && m[2] == 4 && m[3] == 3 && !merr[0],
	    "fixed margins come from the manifest");
	snprintf(missing, sizeof(missing), "%s/missing", root);
	for (size_t i = 0; i < TEST_LEN(inv); i++) check_that(refused(inv[i].d, inv[i].loc, inv[i].b, inv[i].w, inv[i].h, inv[i].s, NULL, 0), inv[i].desc);
	snprintf(broken, sizeof(broken), "%s/broken", root); write_assets(broken, "north-bottom");
	check_that(refused(broken, "top", MAK4_PANEL_BOTTOM, 300, 24, 2, message, sizeof(message)) && strstr(message, "north-bottom") != NULL,
	    "a missing required piece is named in the error");
	mak4_panel_cache_clear(); test_rmtree(root);
}

int main(void) { geom_popups(); geom_docked(); geom_floating(); geom_shadows(); render_run(); return check_finish("Panel"); }
