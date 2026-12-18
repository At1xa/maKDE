#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <ImageIO/ImageIO.h>
#include <dispatch/dispatch.h>
#include <math.h>

static CFArrayRef observe_coverage(CFDictionaryRef config);

#define mkd_background_coverage observe_coverage
#include "../src/menubar/panel-background.c"
#undef mkd_background_coverage

CFArrayRef mkd_background_coverage(CFDictionaryRef config);

#include "../src/image.h"
#include "../src/panel/window-query.h"
#include "helpers.h"

static id query_window;
static CGRect query_before;
static unsigned coverage_queries;
static int query_ordered = 1;

static CFArrayRef
observe_coverage(CFDictionaryRef config)
{
	if (query_window && mkd_coverage_needed(config)) {
		coverage_queries++;
		query_ordered &= CGRectEqualToRect(
			MSG(CGRect, query_window, "frame"), query_before);
	}
	return mkd_background_coverage(config);
}

static CGRect
get_frame(id o)
{
	return MSG(CGRect, o, "frame");
}

static float
get_op(id o)
{
	return MSG(float, o, "opacity");
}

static int
is_hid(id o)
{
	return MSG(BOOL, o, "isHidden") != 0;
}

static id
subs_of(id o)
{
	return MID(o, "sublayers");
}

static id
anim_key(id o, const char *k)
{
	return MSG1(id, o, "animationForKey:", id, STR(k));
}

static id
dict_new(void)
{
	return MID(CLS("NSMutableDictionary"), "dictionary");
}

static id
dict_copy(id base)
{
	return MID(MID(base, "mutableCopy"), "autorelease");
}

static id
dict1(const char *k, id v)
{
	id d = dict_new();

	mkd_put(d, k, v);
	return d;
}

static id
arr1(id a)
{
	return MSG2(id, CLS("NSArray"), "arrayWithObjects:count:", id *, &a,
	            unsigned long, 1);
}

static id
arr2(id a, id b)
{
	id items[2];

	items[0] = a;
	items[1] = b;
	return MSG2(id, CLS("NSArray"), "arrayWithObjects:count:", id *, items,
	            unsigned long, 2);
}

static id
arr3(id a, id b, id c)
{
	id items[3];

	items[0] = a;
	items[1] = b;
	items[2] = c;
	return MSG2(id, CLS("NSArray"), "arrayWithObjects:count:", id *, items,
	            unsigned long, 3);
}

static id
make_panel(CGRect r, BOOL defer)
{
	id p = MSG4(id, MID(CLS("NSPanel"), "alloc"),
	            "initWithContentRect:styleMask:backing:defer:", CGRect, r,
	            unsigned long, 0, unsigned long, 2, BOOL, defer);

	MV1(p, "setReleasedWhenClosed:", BOOL, NO);
	return MID(p, "autorelease");
}

static BOOL
bg_update(struct mkd_panel_bg *bg, id cfg,
          const struct mkd_space_target *targets, size_t count, id hosts,
          BOOL update_app, id *err)
{
	return mkd_panel_bg_update(bg, cfg, targets, count, hosts, update_app,
	                            err);
}

static BOOL
bg_poses(struct mkd_panel_bg *bg, const double *poses, size_t count)
{
	return mkd_panel_bg_update_poses(bg, poses, count);
}

static void
bg_apply(struct mkd_panel_bg *bg, id cfg, id cov, id idx,
         BOOL (^covered)(CGRect, uint64_t), BOOL anim)
{
	mkd_panel_bg_apply_appearance_full(bg, cfg, cov, idx, covered, anim);
}

static id
layers_of(struct mkd_panel_bg *bg, id host)
{
	id art = mkd_panel_bg_content_in_panel(bg, host), subs;
	unsigned long n;

	if (!art || !(n = mkd_count((subs = MID(art, "subviews")))))
		return nil;
	return subs_of(MID(mkd_at(subs, n - 1), "layer"));
}

static void
mask_storage(const char *directory)
{
	static const struct {
		const char *side;
		unsigned borders;
	} hi_cases[4] = {
		{ "north", 0 },
		{ "north", MKD_BORDER_ALL },
		{ "south", MKD_BORDER_TOP },
		{ "south", MKD_BORDER_ALL },
	};
	char err[512] = "";
	struct mkd_frame_assets *assets =
		mkd_frame_assets_open(directory, err, sizeof(err));
	int coverage = 1, compact = 1;
	size_t ci, i;
	unsigned borders;

	if (!assets) {
		fprintf(stderr, "open assets failed: %s\n", err);
		exit(1);
	}
	/* 16 masks @1x covering all border bitmasks. */
	for (borders = 0; borders < 16; borders++) {
		CGImageRef ref_mask, mask;
		size_t rw = 0, rh = 0, mw = 0, mh = 0;
		unsigned char *expected, *actual;

		ref_mask = mkd_frame_assets_render_mask(assets, "north", 128,
		                                        48, 1.0, borders, err,
		                                        sizeof(err));
		mask = mkd_panel_mask(directory, "top", borders, 128, 48, 1.0,
		                      err, sizeof(err));
		expected = mkd_image_pixels(ref_mask, &rw, &rh);
		actual = mkd_image_pixels(mask, &mw, &mh);
		if (expected && actual && rw == mw && rh == mh) {
			for (i = 3; i < rw * rh * 4; i += 4)
				coverage &= (expected[i] == actual[i]);
		} else {
			coverage = 0;
		}
		compact &=
			(mask != NULL && CGImageGetBitsPerPixel(mask) == 8 &&
			 CGImageGetBytesPerRow(mask) == CGImageGetWidth(mask));
		free(expected);
		free(actual);
		CGImageRelease(ref_mask);
		CGImageRelease(mask);
	}
	/* 4 masks @2x covering north/south endpoints. */
	for (ci = 0; ci < TEST_LEN(hi_cases); ci++) {
		const char *side = hi_cases[ci].side;
		const char *loc = !strcmp(side, "south") ? "bottom" : "top";
		unsigned b = hi_cases[ci].borders;
		CGImageRef ref_mask, mask;
		size_t rw = 0, rh = 0, mw = 0, mh = 0;
		unsigned char *expected, *actual;

		ref_mask = mkd_frame_assets_render_mask(
			assets, side, 128, 48, 2.0, b, err, sizeof(err));
		mask = mkd_panel_mask(directory, loc, b, 128, 48, 2.0, err,
		                      sizeof(err));
		expected = mkd_image_pixels(ref_mask, &rw, &rh);
		actual = mkd_image_pixels(mask, &mw, &mh);
		if (expected && actual && rw == mw && rh == mh) {
			for (i = 3; i < rw * rh * 4; i += 4)
				coverage &= (expected[i] == actual[i]);
		} else {
			coverage = 0;
		}
		compact &=
			(mask != NULL && CGImageGetBitsPerPixel(mask) == 8 &&
			 CGImageGetBytesPerRow(mask) == CGImageGetWidth(mask));
		free(expected);
		free(actual);
		CGImageRelease(ref_mask);
		CGImageRelease(mask);
	}
	mkd_frame_assets_close(assets);
	check_that(compact,
	           "Panel masks use one byte per pixel instead of four");
	check_that(coverage,
	           "Alpha-only masks preserve all 16 @1x and 4 @2x border "
	           "combinations");
}

static void
space_opacity(void)
{
	id translucent = MID(CLS("CALayer"), "layer");
	id opaque = MID(CLS("CALayer"), "layer");
	struct mkd_panel_bg *bg = mkd_panel_bg_new();
	id config = dict1("opacityMode", STR("adaptive"));
	id first, second, idx;
	uint64_t spaces[2] = { 41, 42 };
	__block unsigned long calls = 0;
	size_t si;
	unsigned i;

	mkd_put(config, "floating", (id)kCFBooleanTrue);
	MV1(opaque, "setOpacity:", float, 0.0f);
	mkd_panel_bg_animate_opacity(translucent, opaque, 1, YES);
	check_that(anim_key(opaque, "panelOpacity") != nil &&
	                   !anim_key(translucent, "translucentVisibility"),
	           "Coverage changes animate opacity within a Space");
	mkd_panel_bg_animate_opacity(translucent, opaque, 0, NO);
	check_that(get_op(opaque) == 0.0f && get_op(translucent) == 1.0f &&
	                   !anim_key(opaque, "panelOpacity") &&
	                   !anim_key(translucent, "translucentVisibility"),
	           "Entering a desktop clears stale opacity animations "
	           "immediately");
	for (si = 0; si < 2; si++) {
		id panel = make_panel(CGRectMake(0, 0, 64, 24), YES);
		id cv = MID(panel, "contentView");
		id art = MSG1(id, MID(CLS("NSView"), "alloc"),
		              "initWithFrame:", CGRect,
		              MSG(CGRect, cv, "bounds"));
		id ov = MSG1(id, MID(CLS("NSView"), "alloc"),
		             "initWithFrame:", CGRect,
		             MSG(CGRect, art, "bounds"));
		id layers = MID(CLS("NSMutableArray"), "new");
		struct mkd_space_target t = { 0 };

		MV1(art, "setIdentifier:", id, STR("makde.panel-artwork"));
		MV1(ov, "setWantsLayer:", BOOL, YES);
		for (i = 0; i < MKD_PANEL_BG_SHADOW_LAYERS + 2; i++)
			MV1(layers, "addObject:", id,
			    MID(CLS("CALayer"), "layer"));
		MV1(MID(ov, "layer"), "setSublayers:", id, layers);
		CFRelease(layers);
		MV1(art, "addSubview:", id, ov);
		MV1(cv, "addSubview:", id, art);
		CFRelease(ov);
		CFRelease(art);
		MV1(mkd_panel_bg_windows(bg), "addObject:", id, panel);
		MV1(mkd_panel_bg_regions(bg), "addObject:", id,
		    MSG1(id, CLS("NSValue"), "valueWithRect:", CGRect,
		         MSG(CGRect, art, "bounds")));
		t.space = spaces[si];
		mkd_panel_bg_add_target(bg, &t);
	}
	bg_apply(
		bg, config, nil, nil,
		^BOOL(CGRect r, uint64_t s) {
		  (void)r;
		  calls++;
		  return s == 41;
		},
		NO);
	first = mkd_at(layers_of(bg, mkd_at(mkd_panel_bg_windows(bg), 0)),
	                MKD_PANEL_BG_SHADOW_LAYERS + 1);
	second = mkd_at(layers_of(bg, mkd_at(mkd_panel_bg_windows(bg), 1)),
	                 MKD_PANEL_BG_SHADOW_LAYERS + 1);
	check_that(calls == 2 && get_op(first) == 1.0f &&
	                   get_op(second) == 0.0f,
	           "Each Space resolves opacity from its own coverage");
	calls = 0;
	idx = MSG1(id, CLS("NSIndexSet"), "indexSetWithIndex:", unsigned long,
	           1);
	bg_apply(
		bg, config, nil, idx,
		^BOOL(CGRect r, uint64_t s) {
		  (void)r;
		  (void)s;
		  calls++;
		  return YES;
		},
		NO);
	check_that(calls == 1 && get_op(first) == 1.0f &&
	                   get_op(second) == 1.0f,
	           "Updating the destination preserves the inactive Space's "
	           "opacity");
	mkd_panel_bg_clear(bg);
}

static void
validation(id docked)
{
	id invalids[14], empty_arr, bad_vals[3], cfg;
	const char *keys[2] = { "panelAssets", "backgroundOwner" };
	const char *font_error, *error;
	int refused = 1, menu;
	size_t i, ki, vi;

	empty_arr = MID(CLS("NSArray"), "array");
	invalids[0] = dict1("edge", STR("top"));
	invalids[1] = dict1("height", mkd_integer(24));
	invalids[2] = dict1("panelStyle", STR("frame"));
	invalids[3] = dict1("location", STR("left"));
	invalids[4] = dict1("floating", mkd_integer(1));
	invalids[5] = dict1("blurStrength", mkd_integer(-1));
	invalids[6] = dict1("blurStrength", mkd_integer(16));
	invalids[7] = dict1("contrast", (id)kCFBooleanTrue);
	invalids[8] = dict1("saturation", mkd_integer(99));
	invalids[9] = dict1("noiseStrength", mkd_integer(15));
	invalids[10] = dict1("thickness", mkd_integer(-1));
	invalids[11] = dict1("panelAssets", STR("/nonexistent/mkd-panel"));
	invalids[12] = dict1("opacityMode", STR("opacity"));
	invalids[13] = dict1("panelCovered", STR("yes"));
	check_section("Configuration");
	check_that(mkd_panel_bg_validate(docked) == nil,
	           "the docked panel configuration is accepted");
	for (i = 0; i < TEST_LEN(invalids); i++)
		refused &=
			(mkd_length(mkd_panel_bg_validate(invalids[i])) > 0);
	check_that(refused,
	           "legacy keys, wrong types, out-of-range values and missing "
	           "assets are refused");
	bad_vals[0] = mkd_integer(1);
	bad_vals[1] = empty_arr;
	bad_vals[2] = STR("");
	for (ki = 0; ki < 2; ki++) {
		char expected[64];

		snprintf(expected, sizeof(expected), "ERROR: invalid %s.\n",
		         keys[ki]);
		for (vi = 0; vi < 3; vi++) {
			cfg = dict1("integrated", (id)kCFBooleanTrue);
			mkd_put(cfg, keys[ki], bad_vals[vi]);
			error = mkd_surface_validate(cfg);
			check_that(error && !strcmp(error, expected),
			           "shared validation rejects a malformed "
			           "artwork field");
			for (menu = 0; menu < 2; menu++) {
				error = mkd_surface_validate_owner(cfg, menu);
				check_that(error && !strcmp(error, expected),
				           "both owners preserve artwork "
				           "diagnostics");
			}
		}
	}
	cfg = dict1("integrated", (id)kCFBooleanTrue);
	check_that(!mkd_surface_validate_owner(cfg, 0),
	           "a status owner can start without artwork");
	check_that(!mkd_surface_validate_owner(cfg, 1),
	           "a menu owner can start without artwork");
	mkd_put(cfg, "font", mkd_integer(1));
	check_that(!mkd_surface_validate_owner(cfg, 0),
	           "status owners do not require menu fonts");
	font_error = mkd_surface_validate_owner(cfg, 1);
	check_that(font_error && !strcmp(font_error, "ERROR: invalid font.\n"),
	           "menu owners preserve the font check");
	for (menu = 0; menu < 2; menu++) {
		error = mkd_surface_validate_owner(empty_arr, menu);
		check_that(error && !strcmp(error, "ERROR: missing or invalid "
		                                   "bar.json.\n"),
		           "invalid JSON containers are refused");
		error = mkd_surface_validate_owner(
			dict1("panelAssets", STR("/nonexistent/mkd-panel")),
			menu);
		check_that(error && !strcmp(error,
		                            "ERROR: panel: unreadable panel "
		                            "assets.\n"),
		           "unreadable artwork is refused before integration "
		           "checks");
	}
}

static unsigned char *
render_layer_pixels(id layer, size_t pw, size_t ph, double scale)
{
	CGContextRef ctx = mkd_frame_context(pw, ph);
	unsigned char *out;

	if (!ctx)
		return NULL;
	CGContextScaleCTM(ctx, scale, scale);
	MV1(layer, "renderInContext:", CGContextRef, ctx);
	out = malloc(pw * ph * 4);
	if (out)
		memcpy(out, CGBitmapContextGetData(ctx), pw * ph * 4);
	CGContextRelease(ctx);
	return out;
}

static int
pixels_match(CGImageRef ref, id layer, double scale, int tol)
{
	size_t rw = 0, rh = 0, i;
	unsigned char *rpx = mkd_image_pixels(ref, &rw, &rh), *lpx;
	int ok = 1;

	if (!rpx)
		return 0;
	if (!(lpx = render_layer_pixels(layer, rw, rh, scale))) {
		free(rpx);
		return 0;
	}
	for (i = 0; i < rw * rh * 4; i++) {
		if (abs((int)rpx[i] - (int)lpx[i]) > tol) {
			ok = 0;
			break;
		}
	}
	free(rpx);
	free(lpx);
	return ok;
}

struct png_buf_entry {
	size_t w, h;
	unsigned char top[4], bot[4];
	int split;
	CFMutableDataRef data;
};

static struct png_buf_entry png_cache[32];
static size_t png_cache_n;

static void
png_cache_clear(void)
{
	size_t i;

	for (i = 0; i < png_cache_n; i++) {
		if (png_cache[i].data)
			CFRelease(png_cache[i].data);
	}
	png_cache_n = 0;
}

static void
write_png_rgba(const char *path, size_t w, size_t h, unsigned char top[4],
               unsigned char bot[4], int split)
{
	CGContextRef ctx;
	CGImageRef img;
	CFMutableDataRef data;
	CGImageDestinationRef dst;
	size_t i;

	for (i = 0; i < png_cache_n; i++) {
		if (png_cache[i].w == w && png_cache[i].h == h &&
		    png_cache[i].split == split &&
		    memcmp(png_cache[i].top, top, 4) == 0 &&
		    (!split || memcmp(png_cache[i].bot, bot, 4) == 0)) {
			test_write_bytes(
				path, CFDataGetBytePtr(png_cache[i].data),
				(size_t)CFDataGetLength(png_cache[i].data),
				0644);
			return;
		}
	}
	ctx = mkd_frame_context(w, h);
	CHECK(ctx != NULL);
	if (split) {
		CGContextSetRGBFillColor(ctx, bot[0] / 255.0, bot[1] / 255.0,
		                         bot[2] / 255.0, bot[3] / 255.0);
		CGContextFillRect(ctx, CGRectMake(0, 0, w, h));
		CGContextSetRGBFillColor(ctx, top[0] / 255.0, top[1] / 255.0,
		                         top[2] / 255.0, top[3] / 255.0);
		CGContextFillRect(
			ctx, CGRectMake(0, h / 2.0, w / 2.0, h - h / 2.0));
	} else {
		CGContextSetRGBFillColor(ctx, top[0] / 255.0, top[1] / 255.0,
		                         top[2] / 255.0, top[3] / 255.0);
		CGContextFillRect(ctx, CGRectMake(0, 0, w, h));
	}
	img = CGBitmapContextCreateImage(ctx);
	CGContextRelease(ctx);
	data = CFDataCreateMutable(NULL, 0);
	CHECK(img && data);
	dst = CGImageDestinationCreateWithData(data, CFSTR("public.png"), 1,
	                                       NULL);
	CHECK(dst != NULL);
	CGImageDestinationAddImage(dst, img, NULL);
	CHECK(CGImageDestinationFinalize(dst));
	CFRelease(dst);
	CGImageRelease(img);
	test_write_bytes(path, CFDataGetBytePtr(data),
	                 (size_t)CFDataGetLength(data), 0644);
	if (png_cache_n < TEST_LEN(png_cache)) {
		struct png_buf_entry *e = &png_cache[png_cache_n++];

		e->w = w;
		e->h = h;
		memcpy(e->top, top, 4);
		memcpy(e->bot, bot, 4);
		e->split = split;
		e->data = data;
	} else {
		CFRelease(data);
	}
}

static void
nine_slice_and_tiling(const char *panel_dir,
                      const struct mkd_space_target *targets, id host)
{
	static const char *const prefixes[3] = { "north-normal", "north",
	                                         "mask-north" };
	static const char *const names[9] = {
		"center",  "top",      "bottom",     "left",       "right",
		"topleft", "topright", "bottomleft", "bottomright"
	};
	char root[PATH_MAX], tile_dir[512], comp_dir[512], broken_dir[512];
	char p[512], err[256] = "";
	FILE *fp;
	struct mkd_frame_assets *ta, *ca;
	const struct mkd_frame_piece *tp;
	struct mkd_frame_piece_rect parts[MKD_FRAME_PARTS];
	int composed = -1;
	unsigned char red[4] = { 255, 0, 0, 255 },
		      blue[4] = { 0, 0, 255, 255 };
	unsigned char green[4] = { 0, 200, 0, 200 },
		      yellow[4] = { 255, 255, 0, 255 };
	unsigned char white[4] = { 255, 255, 255, 255 },
		      dark[4] = { 20, 40, 80, 180 };
	struct mkd_panel_bg *bg = mkd_panel_bg_new();
	id screen = targets[0].screen;
	id tile_cfg, comp_cfg, t_frame, mask_root, host2, f0, f1, verr, bcfg;
	id csubs, first_sub;
	struct mkd_surface ts, cs;
	struct mkd_space_target two[2];
	CGImageRef t_ref, c_ref;
	CGFloat scale = MSG(CGFloat, screen, "backingScaleFactor");
	size_t pi, ni, vb = 0, ve = 0;

	if (scale <= 0)
		scale = 1.0;
	check_section(
		"GPU 9-slice, multi-hyphen tiling, and Y-axis orientation");
	test_mkdtemp(root, sizeof(root), "mkd-bg-9slice");
	snprintf(tile_dir, sizeof(tile_dir), "%s/tiled", root);
	test_mkdir_p(tile_dir);
	snprintf(p, sizeof(p), "%s/pieces.tsv", tile_dir);
	CHECK((fp = fopen(p, "w")) != NULL);
	fprintf(fp,
	        "frame\tnorth-normal\t0\ntile\tnorth-normal\t1\nframe\tnorth"
	        "\t0\ntile\tnorth\t1\nmargins\tnorth\t4\t4\t4\t4\n");
	for (pi = 0; pi < 3; pi++) {
		for (ni = 0; ni < 9; ni++) {
			size_t px = (size_t)(4 * scale);
			unsigned char *c =
				pi == 2                      ? white :
				!strcmp(names[ni], "top")    ? green :
				!strcmp(names[ni], "bottom") ? white :
				!strcmp(names[ni], "center") ? red :
							       yellow;

			snprintf(p, sizeof(p), "%s/%s-%s.png", tile_dir,
			         prefixes[pi], names[ni]);
			write_png_rgba(
				p, px, px, c,
				pi != 2 && !strcmp(names[ni], "center") ?
					blue :
					c,
				pi != 2 && !strcmp(names[ni], "center"));
			fprintf(fp, "%s-%s\t4\t4\n", prefixes[pi], names[ni]);
		}
	}
	fclose(fp);

	ta = mkd_frame_assets_open(tile_dir, err, sizeof(err));
	CHECK(ta != NULL);
	tp = mkd_frame_assets_find(ta, "north-normal-center");
	check_that(tp && tp->tile == 1,
	           "piece_is_tiled matches multi-hyphen prefixes like "
	           "north-normal-center");
	check_that(mkd_frame_assets_layout(ta, "north", 200, 48,
	                                    MKD_BORDER_ALL, parts, &composed,
	                                    NULL, err, sizeof(err)) &&
	                   composed == 0 && parts[MKD_FRAME_CENTER].x == 4 &&
	                   parts[MKD_FRAME_TOP].y == 0 &&
	                   parts[MKD_FRAME_BOTTOM].y == 44,
	           "mkd_frame_assets_layout resolves uncomposed 9-slice "
	           "rects");

	tile_cfg = dict1("panelAssets", STR(tile_dir));
	mkd_put(tile_cfg, "location", STR("top"));
	mkd_put(tile_cfg, "thickness", mkd_integer(48));
	mkd_put(tile_cfg, "floating", (id)kCFBooleanTrue);
	mkd_put(tile_cfg, "integrated", (id)kCFBooleanTrue);
	mkd_panel_bg_set_floatingness(1.0);
	check_that(bg_update(bg, tile_cfg, targets, 1, arr1(host), NO, NULL),
	           "tiled uncomposed theme mounts GPU 9-slice layers");
	t_frame = mkd_at(layers_of(bg, host), MKD_PANEL_BG_SHADOW_LAYERS);
	ts = mkd_panel_bg_surface(tile_cfg, screen, NO);
	t_ref = mkd_frame_assets_render_borders(
		ta, "north", ts.frame.size.width, 48, scale, ts.borders, err,
		sizeof(err));
	csubs = subs_of(mkd_at(subs_of(t_frame), MKD_FRAME_CENTER));
	first_sub = mkd_count(csubs) ? mkd_at(csubs, 0) : nil;
	check_that(MID(t_frame, "contents") == nil &&
	                   mkd_kind(first_sub, "CAReplicatorLayer") &&
	                   pixels_match(t_ref, t_frame, scale, 2),
	           "GPU CAReplicatorLayer tiling + uncomposed borders match "
	           "CPU reference pixel-for-pixel");
	CGImageRelease(t_ref);
	mkd_frame_assets_close(ta);

	/* Composed theme with asymmetric top (green) vs bottom (white) borders
	 * to verify Y-axis orientation and maskRoot.contentsScale. */
	snprintf(comp_dir, sizeof(comp_dir), "%s/comp", root);
	test_mkdir_p(comp_dir);
	snprintf(p, sizeof(p), "%s/pieces.tsv", comp_dir);
	CHECK((fp = fopen(p, "w")) != NULL);
	fprintf(fp, "frame\tnorth\t1\nmargins\tnorth\t6\t6\t6\t6\n");
	for (pi = 0; pi < 2; pi++) {
		const char *pfx = pi == 0 ? "north" : "mask-north";

		for (ni = 0; ni < 9; ni++) {
			double w = (!strcmp(names[ni], "center") ||
			            !strcmp(names[ni], "top") ||
			            !strcmp(names[ni], "bottom")) ?
			                   5 :
			                   7;
			double h = (!strcmp(names[ni], "center") ||
			            !strcmp(names[ni], "left") ||
			            !strcmp(names[ni], "right")) ?
			                   5 :
			                   7;
			unsigned char *c =
				pi == 1                      ? white :
				!strcmp(names[ni], "center") ? dark :
				!strcmp(names[ni], "top")    ? green :
				!strcmp(names[ni], "bottom") ? white :
							       yellow;

			snprintf(p, sizeof(p), "%s/%s-%s.png", comp_dir, pfx,
			         names[ni]);
			write_png_rgba(p, (size_t)(w * scale),
			               (size_t)(h * scale), c, c, 0);
			fprintf(fp, "%s-%s\t%g\t%g\n", pfx, names[ni], w, h);
		}
	}
	fclose(fp);
	comp_cfg = dict_copy(tile_cfg);
	mkd_put(comp_cfg, "panelAssets", STR(comp_dir));
	check_that(bg_update(bg, comp_cfg, targets, 1, arr1(host), NO, NULL),
	           "composed theme mounts GPU 9-slice layers");
	t_frame = mkd_at(layers_of(bg, host), MKD_PANEL_BG_SHADOW_LAYERS);
	ca = mkd_frame_assets_open_side(comp_dir, "north", err, sizeof(err));
	cs = mkd_panel_bg_surface(comp_cfg, screen, NO);
	c_ref = mkd_frame_assets_render_borders(
		ca, "north", cs.frame.size.width, 48, scale, cs.borders, err,
		sizeof(err));
	mask_root = MID(mkd_at(subs_of(t_frame), MKD_FRAME_CENTER), "mask");
	check_that(mask_root != nil &&
	                   MSG(CGFloat, mask_root, "contentsScale") == scale &&
	                   pixels_match(c_ref, t_frame, scale, 2),
	           "composed GPU 9-slice places top and bottom borders on the "
	           "exact right edges");
	CGImageRelease(c_ref);
	mkd_frame_assets_close(ca);

	/* Multi-Space asset texture sharing. */
	host2 = make_panel(CGRectMake(0, 0, 400, 48), YES);
	two[0] = targets[0];
	two[1] = targets[0];
	two[1].space += 1;
	two[1].parent += 1;
	bcfg = dict1("panelAssets", STR(panel_dir));
	mkd_put(bcfg, "location", STR("top"));
	mkd_put(bcfg, "thickness", mkd_integer(48));
	bg_update(bg, bcfg, two, 2, arr2(host, host2), NO, NULL);
	f0 = mkd_at(subs_of(mkd_at(layers_of(bg, host),
	                             MKD_PANEL_BG_SHADOW_LAYERS)),
	             MKD_FRAME_BOTTOM);
	f1 = mkd_at(subs_of(mkd_at(layers_of(bg, host2),
	                             MKD_PANEL_BG_SHADOW_LAYERS)),
	             MKD_FRAME_BOTTOM);
	check_that(MID(f0, "contents") != nil &&
	                   MID(f0, "contents") == MID(f1, "contents"),
	           "Multiple Spaces share the exact same cached piece "
	           "CGImageRef textures");
	mkd_panel_bg_clear(bg);
	MV(host2, "close");

	/* Broken manifest validation without allocating full-width rasters. */
	snprintf(broken_dir, sizeof(broken_dir), "%s/broken", root);
	test_mkdir_p(broken_dir);
	snprintf(p, sizeof(p), "%s/pieces.tsv", broken_dir);
	CHECK((fp = fopen(p, "w")) != NULL);
	fprintf(fp,
	        "frame\tnorth\t0\nmargins\tnorth\t6\t6\t6\t6\nnorth-center\t5"
	        "\t5\n");
	fclose(fp);
	snprintf(p, sizeof(p), "%s/north-center.png", broken_dir);
	write_png_rgba(p, 10, 10, dark, dark, 0);
	mkd_panel_cache_clear();
	bcfg = dict1("panelAssets", STR(broken_dir));
	mkd_put(bcfg, "location", STR("top"));
	mkd_put(bcfg, "thickness", mkd_integer(48));
	verr = mkd_panel_bg_validate(bcfg);
	mkd_panel_cache_usage(&vb, &ve);
	check_that(verr &&
	                   strstr(MSG(const char *, verr, "UTF8String"),
	                          "north-bottom") != NULL &&
	                   vb == 0 && ve == 0,
	           "mkd_panel_bg_validate catches missing pieces with zero "
	           "CPU frame raster allocation");
	test_rmtree(root);
}

static void
composition(id docked, const struct mkd_space_target *targets,
            size_t ntargets, id host, id root, id tasks)
{
	struct mkd_panel_bg *bg = mkd_panel_bg_new();
	id screen = targets[0].screen;
	struct mkd_surface s = mkd_panel_bg_surface(docked, screen, NO);
	id artwork, layers, frame, opaque, bottom = nil, subs, fallback_cfg,
					   covered_cfg;
	unsigned long t, tiles = 0;
	char err[256] = "";
	struct mkd_frame_assets *fa;
	CGImageRef ref;
	CGFloat scale = MSG(CGFloat, screen, "backingScaleFactor");
	float saved_opacity;

	if (scale <= 0)
		scale = 1.0;
	check_section("Composition inside the host window (48 pt docked)");
	covered_cfg = mkd_ar(MID(docked, "mutableCopy"));
	mkd_put(covered_cfg, "panelCovered", (id)kCFBooleanTrue);
	bg_update(bg, covered_cfg, targets, ntargets, arr1(host), YES, NULL);
	artwork = mkd_panel_bg_content_in_panel(bg, host);
	check_that(mkd_count(mkd_panel_bg_windows(bg)) == 1 &&
	                   mkd_at(mkd_panel_bg_windows(bg), 0) == host,
	           "no window other than the host is allocated");
	check_that(MID(host, "contentView") == root &&
	                   MID(tasks, "superview") == root &&
	                   MID(artwork, "superview") == root,
	           "artwork joins the host's content view");
	check_that(mkd_at(MID(root, "subviews"), 0) == artwork,
	           "artwork is below the task content");
	check_that(CGRectEqualToRect(get_frame(host),
	                             CGRectMake(CGRectGetMinX(s.window),
	                                        CGRectGetMinY(s.window) - 8,
	                                        s.window.size.width,
	                                        s.window.size.height + 8)),
	           "host frame is the panel plus the 8 pt shadow margin below "
	           "it");
	check_equal_ull(
		s.borders, MKD_PANEL_BOTTOM,
		"docked full-width panel draws only its bottom border");
	layers = layers_of(bg, host);
	frame = mkd_at(layers, MKD_PANEL_BG_SHADOW_LAYERS);
	opaque = mkd_at(layers, MKD_PANEL_BG_SHADOW_LAYERS + 1);
	check_that(
		CGRectEqualToRect(get_frame(frame),
		                  CGRectMake(0, 8, s.window.size.width, 48)),
		"frame layer sits above the shadow band");
	check_that(CGRectEqualToRect(get_frame(opaque), get_frame(frame)) &&
	                   MID(opaque, "contents") == nil &&
	                   mkd_count(subs_of(opaque)) == MKD_FRAME_PARTS,
	           "the opaque panel frame is stacked over it using GPU "
	           "9-slice sublayers");
	for (t = 0; t < MKD_PANEL_BG_SHADOW_LAYERS; t++) {
		if (!is_hid(mkd_at(layers, t))) {
			tiles++;
			bottom = mkd_at(layers, t);
		}
	}
	check_that(
		tiles == 1 &&
			CGRectEqualToRect(
				get_frame(bottom),
				CGRectMake(0, 0, s.window.size.width, 16)) &&
			MID(bottom, "contents") != nil,
		"the shadow is one 16 pt bottom tile, half under the panel");
	subs = subs_of(frame);
	check_that(MID(frame, "contents") == nil &&
	                   mkd_count(subs) == MKD_FRAME_PARTS &&
	                   !is_hid(mkd_at(subs, MKD_FRAME_CENTER)) &&
	                   !is_hid(mkd_at(subs, MKD_FRAME_BOTTOM)) &&
	                   is_hid(mkd_at(subs, MKD_FRAME_TOP)) &&
	                   is_hid(mkd_at(subs, MKD_FRAME_TOPLEFT)) &&
	                   CGRectEqualToRect(
				   get_frame(mkd_at(subs, MKD_FRAME_BOTTOM)),
				   CGRectMake(0, 0, s.frame.size.width, 7)),
	           "the frame layer composes GPU piece sublayers with only "
	           "bottom border visible when docked");
	fa = mkd_frame_assets_open_side(MSG(const char *,
	                                     mkd_get(docked, "panelAssets"),
	                                     "UTF8String"),
	                                 "north", err, sizeof(err));
	ref = fa ? mkd_frame_assets_render_borders(
			   fa, "north", s.frame.size.width, 48, scale,
			   s.borders, err, sizeof(err)) :
	           NULL;
	saved_opacity = get_op(frame);
	mkd_tx_begin();
	MV1(frame, "setOpacity:", float, 1.0f);
	mkd_tx_commit();
	check_that(ref && pixels_match(ref, frame, scale, 2),
	           "GPU 9-slice composition matches Oxygen CPU render "
	           "pixel-for-pixel including bottom glint");
	mkd_tx_begin();
	MV1(frame, "setOpacity:", float, saved_opacity);
	mkd_tx_commit();
	CGImageRelease(ref);
	mkd_frame_assets_close(fa);

	fallback_cfg = dict1("location", STR("top"));
	mkd_put(fallback_cfg, "thickness", mkd_integer(48));
	mkd_put(fallback_cfg, "background",
	         arr3(mkd_integer(1), mkd_integer(0), mkd_integer(0)));
	bg_update(bg, fallback_cfg, targets, ntargets, arr1(host), YES, NULL);
	layers = layers_of(bg, host);
	frame = mkd_at(layers, MKD_PANEL_BG_SHADOW_LAYERS);
	opaque = mkd_at(layers, MKD_PANEL_BG_SHADOW_LAYERS + 1);
	check_that(!MID(frame, "contents") && !mkd_count(subs_of(frame)) &&
	                   MSG(CGColorRef, frame, "backgroundColor") &&
	                   !mkd_count(subs_of(opaque)),
	           "without panel assets the frame is the configured colour "
	           "with no piece sublayers");
	mkd_panel_bg_clear(bg);
	check_that(MID(tasks, "superview") == root &&
	                   mkd_count(MID(root, "subviews")) == 1 &&
	                   !mkd_count(mkd_panel_bg_windows(bg)),
	           "clear() removes only the artwork");
}

static void
animation(id docked, const struct mkd_space_target *targets, size_t ntargets,
          id host)
{
	static const double poses[5] = { 0.85, 0.63, 0.5, 0.37, 0.15 };
	struct mkd_panel_bg *bg = mkd_panel_bg_new();
	id config = dict_copy(docked);
	id screen = targets[0].screen, blur_cfg, fx, backdrop, frame_layer;
	id subs, center_sub, tl_sub, tr_sub, bl_sub, br_sub, bottom_contents;
	id empty_arr = MID(CLS("NSArray"), "array"), err = nil, reg0;
	CGRect envelope, rf, rd, rfs, sf = get_frame(screen);
	CGSize sz7 = CGSizeMake(7, 7);
	int fixed = 1, thickness = 1, smooth = 1, cached = 1;
	int corners = 1, immediate = 1;
	size_t bytes_before = 0, entries_before = 0;
	size_t bytes_mid = 0, entries_mid = 0, pi;
	double zero = 0.0;

	mkd_put(config, "integrated", (id)kCFBooleanTrue);
	mkd_put(config, "floating", (id)kCFBooleanTrue);
	blur_cfg = dict_copy(config);
	mkd_put(blur_cfg, "blurStrength", mkd_integer(5));

	check_section("Floating animation (continuous GPU 9-slice poses 1.0 "
	              "-> 0.0)");
	mkd_panel_cache_clear();
	mkd_panel_bg_set_floatingness(1.0);
	bg_update(bg, config, targets, ntargets, arr1(host), YES, NULL);
	envelope = get_frame(host);
	frame_layer =
		mkd_at(layers_of(bg, host), MKD_PANEL_BG_SHADOW_LAYERS);
	subs = subs_of(frame_layer);
	check_that(MID(frame_layer, "contents") == nil &&
	                   mkd_count(subs) == MKD_FRAME_PARTS,
	           "Floating endpoint uses GPU 9-slice sublayers with zero "
	           "full-width frame bitmap");
	center_sub = mkd_at(subs, MKD_FRAME_CENTER);
	tl_sub = mkd_at(subs, MKD_FRAME_TOPLEFT);
	tr_sub = mkd_at(subs, MKD_FRAME_TOPRIGHT);
	bl_sub = mkd_at(subs, MKD_FRAME_BOTTOMLEFT);
	br_sub = mkd_at(subs, MKD_FRAME_BOTTOMRIGHT);
	bottom_contents = MID(mkd_at(subs, MKD_FRAME_BOTTOM), "contents");
	check_that(!is_hid(tl_sub) && !is_hid(tr_sub) && !is_hid(bl_sub) &&
	                   !is_hid(br_sub) &&
	                   CGSizeEqualToSize(get_frame(tl_sub).size, sz7) &&
	                   CGSizeEqualToSize(get_frame(tr_sub).size, sz7) &&
	                   CGSizeEqualToSize(get_frame(bl_sub).size, sz7) &&
	                   CGSizeEqualToSize(get_frame(br_sub).size, sz7),
	           "Floating endpoint renders 1:1 7x7 corner piece layers");
	mkd_panel_cache_usage(&bytes_before, &entries_before);
	check_that(bytes_before < 32768,
	           "Panel cache holds only compact backdrop masks, no "
	           "full-width frame rasters");

	/* Boundary + interior pose sweep p in {1.0, 0.99, 0.9..0.1, 0.01}
	 * (plus 0.0 settle below = 13 steps) checking monotonicity and exact
	 * 7x7 corner invariance (zero cache growth before settle). */
	{
		static const double sweep[12] = { 1.0, 0.99, 0.9, 0.8,
		                                  0.7, 0.6,  0.5, 0.4,
		                                  0.3, 0.2,  0.1, 0.01 };
		double prev_w = -1.0;
		size_t step;

		for (step = 0; step < TEST_LEN(sweep); step++) {
			double p = sweep[step];
			double ew = sf.size.width -
			            2.0 * MKD_PANEL_FLOATING_GAP * p;
			CGRect ff, trf, brf, bf;

			CHECK(bg_poses(bg, &p, 1));
			ff = get_frame(frame_layer);
			trf = get_frame(tr_sub);
			brf = get_frame(br_sub);
			subs = subs_of(frame_layer);
			bf = get_frame(mkd_at(subs, MKD_FRAME_BOTTOM));
			fixed &= CGRectEqualToRect(get_frame(host), envelope);
			thickness &= (ff.size.height == 48);
			smooth &= fabs(ff.size.width - ew) < 1e-6;
			if (prev_w >= 0.0)
				smooth &= (ff.size.width > prev_w);
			prev_w = ff.size.width;
			corners &=
				!is_hid(tl_sub) && !is_hid(tr_sub) &&
				!is_hid(bl_sub) && !is_hid(br_sub) &&
				CGSizeEqualToSize(get_frame(tl_sub).size,
				                  sz7) &&
				CGSizeEqualToSize(trf.size, sz7) &&
				CGSizeEqualToSize(get_frame(bl_sub).size,
				                  sz7) &&
				CGSizeEqualToSize(brf.size, sz7) &&
				fabs(CGRectGetMinX(trf) - (ew - 7.0)) < 1e-6 &&
				fabs(CGRectGetMinX(brf) - (ew - 7.0)) < 1e-6 &&
				fabs(bf.size.width - (ew - 14.0)) < 1e-6;
			cached &= (MID(frame_layer, "contents") == nil) &&
			          (mkd_at(subs, MKD_FRAME_CENTER) ==
			           center_sub) &&
			          (MID(mkd_at(subs, MKD_FRAME_BOTTOM),
			               "contents") == bottom_contents);
		}
	}
	(void)poses;
	(void)pi;
	mkd_panel_cache_usage(&bytes_mid, &entries_mid);
	check_that(fixed, "the host window frame stays fixed while docking");
	check_that(thickness,
	           "the body stays 48 pt for every continuous pose");
	check_that(smooth,
	           "continuous poses interpolate panel width sub-pixel "
	           "smoothly");
	check_that(corners,
	           "all four corners keep exact 1:1 pixel dimensions across "
	           "every continuous pose");
	check_that(cached && entries_mid == entries_before &&
	                   bytes_mid == bytes_before,
	           "Intermediate GPU poses reuse piece layers and textures "
	           "with zero CPU raster growth");
	check_that(bg_poses(bg, &zero, 1),
	           "updatePoses settles at docked pose 0.0");
	subs = subs_of(frame_layer);
	check_that(MID(frame_layer, "contents") == nil && is_hid(tl_sub) &&
	                   is_hid(tr_sub) && is_hid(bl_sub) &&
	                   is_hid(br_sub) &&
	                   is_hid(mkd_at(subs, MKD_FRAME_TOP)) &&
	                   !is_hid(mkd_at(subs, MKD_FRAME_BOTTOM)) &&
	                   CGRectEqualToRect(
				   get_frame(mkd_at(subs, MKD_FRAME_BOTTOM)),
				   CGRectMake(0, 0, sf.size.width, 7)),
	           "Docked endpoint hides side/corner pieces and expands "
	           "bottom border to full width");
	check_that(!bg_update(bg, config, targets, 1, empty_arr, NO, &err) &&
	                   mkd_length(err) > 0,
	           "Mismatched host/target counts fail cleanly without "
	           "NSCAssert");
	mkd_panel_bg_set_floatingness(1.0);
	rf = mkd_panel_bg_coverage_region(config, screen, NO);
	mkd_panel_bg_set_floatingness(0.0);
	rd = mkd_panel_bg_coverage_region(config, screen, NO);
	rfs = mkd_panel_bg_coverage_region(config, screen, YES);
	reg0 = mkd_at(mkd_panel_bg_regions(bg), 0);
	check_that(CGRectEqualToRect(rf, rd) &&
	                   CGRectGetMaxY(sf) - CGRectGetMinY(rd) == 65.0 &&
	                   MSG(CGRect, reg0, "rectValue").size.height ==
	                           rf.size.height &&
	                   CGRectEqualToRect(MSG(CGRect, reg0, "rectValue"),
	                                     rf) &&
	                   CGRectGetMaxY(sf) - CGRectGetMinY(rfs) == 49.0,
	           "Coverage region stays canonical 65 pt across desktop "
	           "poses and 49 pt in fullscreen");
	mkd_panel_bg_set_floatingness(1.0);
	mkd_panel_bg_clear(bg);
	bg_update(bg, blur_cfg, targets, ntargets, arr1(host), NO, NULL);
	fx = mkd_at(MID(mkd_panel_bg_content_in_panel(bg, host), "subviews"),
	             0);
	check_that(MSG(BOOL, fx, "wantsLayer") && MID(fx, "layer") != nil,
	           "Panel effect view becomes layer-backed immediately on "
	           "installation");
	if (mkd_panel_material_owned(fx) &&
	    mkd_count(subs_of(MID(fx, "layer"))) == 1) {
		double mid = 0.5;
		id mask;

		backdrop = mkd_at(subs_of(MID(fx, "layer")), 0);
		immediate &= CGSizeEqualToSize(get_frame(backdrop).size,
		                               get_frame(fx).size);
		bg_poses(bg, &mid, 1);
		mask = MID(backdrop, "mask");
		immediate &= CGSizeEqualToSize(get_frame(backdrop).size,
		                               get_frame(fx).size) &&
		             (!mask || CGSizeEqualToSize(get_frame(mask).size,
		                                         get_frame(fx).size));
		bg_poses(bg, &zero, 1);
		mask = MID(backdrop, "mask");
		immediate &= CGSizeEqualToSize(get_frame(backdrop).size,
		                               get_frame(fx).size) &&
		             (!mask || CGSizeEqualToSize(get_frame(mask).size,
		                                         get_frame(fx).size));
		check_that(immediate,
		           "Backdrop and mask layers resize synchronously "
		           "with continuous panel poses");
	}
	mkd_panel_bg_set_floatingness(1.0);
	mkd_panel_bg_clear(bg);
	{
		id nonflt = dict_copy(docked);
		struct mkd_surface ns;
		struct mkd_panel_config nc;
		id pcfg;
		CGRect sf = get_frame(targets[0].screen);

		mkd_put(nonflt, "floating", (id)kCFBooleanFalse);
		nc = mkd_surface_config(nonflt);
		ns = mkd_panel_bg_surface(nonflt, targets[0].screen, NO);
		pcfg = mkd_panel_bg_presentation_config(nonflt, NO);
		check_that(
			nc.floating == 0 && ns.geometry.frame.y == 0 &&
				ns.geometry.frame.w ==
					(int)lround(sf.size.width) &&
				!mkd_flag(mkd_get(pcfg, "floating")),
			"Non-floating configuration keeps zero floating gap "
			"and docked pose");
	}
	{
		id bot = dict_copy(docked);
		struct mkd_surface bs;
		CGRect sf = get_frame(targets[0].screen);

		mkd_put(bot, "location", STR("bottom"));
		mkd_put(bot, "floating", (id)kCFBooleanFalse);
		bs = mkd_panel_bg_surface(bot, targets[0].screen, NO);
		check_that(bs.geometry.window.y ==
		                           (int)lround(sf.size.height) - 48 &&
		                   bs.borders == 1u,
		           "Bottom docked configuration pins to bottom edge "
		           "with desktop-facing top border");
	}
}

static float
opaque_opacity(struct mkd_panel_bg *bg, id base, const char *k1, id v1,
               const char *k2, id v2, const struct mkd_space_target *targets,
               size_t ntargets, id host)
{
	id cfg = dict_copy(base);

	if (k1)
		mkd_put(cfg, k1, v1);
	if (k2)
		mkd_put(cfg, k2, v2);
	bg_update(bg, cfg, targets, ntargets, arr1(host), YES, NULL);
	return get_op(
		mkd_at(layers_of(bg, host), MKD_PANEL_BG_SHADOW_LAYERS + 1));
}

static void
opacity(id docked, const struct mkd_space_target *targets, size_t ntargets,
        id host)
{
	struct mkd_panel_bg *bg = mkd_panel_bg_new();
	id layers, translucent, solid;
	id hold, fade, cfg_yes, cfg_no, empty_idx;
	__block uint64_t evaluated = 0;

	check_section("panelOpacity (Panel.qml:196-214); panelCovered pins "
	              "the covered state");
	check_that(opaque_opacity(bg, docked, "panelCovered",
	                          (id)kCFBooleanFalse, NULL, NULL, targets,
	                          ntargets, host) == 0.0f,
	           "adaptive, uncovered: translucent");
	check_that(opaque_opacity(bg, docked, "panelCovered",
	                          (id)kCFBooleanTrue, NULL, NULL, targets,
	                          ntargets, host) == 1.0f,
	           "adaptive, covered: opaque");
	layers = layers_of(bg, host);
	translucent = mkd_at(layers, MKD_PANEL_BG_SHADOW_LAYERS);
	solid = mkd_at(layers, MKD_PANEL_BG_SHADOW_LAYERS + 1);
	check_that(get_op(translucent) == 0.0f,
	           "settled opaque stops painting the translucent frame");
	hold = anim_key(translucent, "translucentVisibility");
	check_that(MSG1(BOOL, MID(hold, "calculationMode"), "isEqual:", id,
	                kCAAnimationDiscrete) &&
	                   MSG1(BOOL, MID(hold, "values"), "isEqual:", id,
	                        arr2(mkd_integer(1), mkd_integer(0))) &&
	                   fabs(MSG(double, hold, "duration") - 0.2) < 1e-9,
	           "the translucent frame is held visible until the 200 ms "
	           "fade ends");
	fade = anim_key(solid, "panelOpacity");
	cfg_yes = dict_copy(docked);
	mkd_put(cfg_yes, "panelCovered", (id)kCFBooleanTrue);
	mkd_panel_bg_apply_appearance(bg, cfg_yes);
	check_that(fade && anim_key(solid, "panelOpacity") == fade &&
	                   anim_key(translucent, "translucentVisibility") ==
	                           hold,
	           "an unchanged appearance does not restart the fade");
	check_that(opaque_opacity(bg, docked, "panelCovered",
	                          (id)kCFBooleanFalse, NULL, NULL, targets,
	                          ntargets, host) == 0.0f &&
	                   get_op(translucent) == 1.0f &&
	                   !anim_key(translucent, "translucentVisibility"),
	           "fading back shows the translucent frame at once");
	bg_apply(bg, cfg_yes, nil, nil, NULL, NO);
	check_that(get_op(solid) == 1.0f && get_op(translucent) == 0.0f &&
	                   !anim_key(solid, "panelOpacity") &&
	                   !anim_key(translucent, "translucentVisibility"),
	           "Space changes settle both frame layers without a "
	           "cross-Space fade");
	cfg_no = dict_copy(docked);
	mkd_put(cfg_no, "panelCovered", (id)kCFBooleanFalse);
	empty_idx = MID(CLS("NSIndexSet"), "indexSet");
	bg_apply(bg, cfg_no, nil, empty_idx, NULL, NO);
	check_that(get_op(solid) == 1.0f,
	           "Inactive Space appearance is retained");
	bg_apply(
		bg, docked, nil, nil,
		^BOOL(CGRect r, uint64_t s) {
		  (void)r;
		  evaluated = s;
		  return NO;
		},
		NO);
	check_that(evaluated == targets[0].space && get_op(solid) == 0.0f &&
	                   get_op(translucent) == 1.0f,
	           "Coverage uses the panel's own Space and clears opacity "
	           "immediately");
	check_that(opaque_opacity(bg, docked, "opacityMode", STR("opaque"),
	                          NULL, NULL, targets, ntargets, host) == 1.0f,
	           "opaque mode is opaque");
	check_that(opaque_opacity(bg, docked, "opacityMode",
	                          STR("translucent"), "panelCovered",
	                          (id)kCFBooleanTrue, targets, ntargets,
	                          host) == 0.0f,
	           "translucent mode ignores covering");

	/* Full 3x2x2x2 opacity transition matrix (from both initial states):
	 * mode x covered x animate x active_space. */
	{
		static const char *const modes[3] = { "adaptive", "opaque",
		                                      "translucent" };
		id active_idx = MSG1(id, CLS("NSIndexSet"),
		                     "indexSetWithIndex:", unsigned long, 0);
		int k, ok = 1;

		CHECK(opaque_opacity(bg, docked, "panelCovered",
		                     (id)kCFBooleanTrue, NULL, NULL, targets,
		                     ntargets, host) == 1.0f);
		layers = layers_of(bg, host);
		translucent = mkd_at(layers, MKD_PANEL_BG_SHADOW_LAYERS);
		solid = mkd_at(layers, MKD_PANEL_BG_SHADOW_LAYERS + 1);

		for (k = 0; k < 48; k++) {
			int start = (k / 24) & 1;
			int mi = (k / 8) % 3;
			int cov = (k / 4) & 1;
			int anm = (k / 2) & 1;
			int act = k & 1;
			id c = dict_copy(docked);
			id idx_set = act ? active_idx : empty_idx;
			id cov_start = start ? (id)kCFBooleanTrue :
			                       (id)kCFBooleanFalse;
			id cov_val =
				cov ? (id)kCFBooleanTrue : (id)kCFBooleanFalse;
			float prev_op, want_op, want_tr;

			mkd_put(c, "opacityMode", STR("adaptive"));
			mkd_put(c, "panelCovered", cov_start);
			bg_apply(bg, c, nil, active_idx, NULL, NO);
			prev_op = get_op(solid);

			mkd_put(c, "opacityMode", STR(modes[mi]));
			mkd_put(c, "panelCovered", cov_val);
			bg_apply(bg, c, nil, idx_set, NULL, anm ? YES : NO);

			if (!act) {
				ok &= (get_op(solid) == prev_op);
				continue;
			}
			want_op = (mi == 1 || (mi == 0 && cov)) ? 1.0f : 0.0f;
			want_tr = want_op == 1.0f ? 0.0f : 1.0f;
			ok &= (get_op(solid) == want_op);
			ok &= (get_op(translucent) == want_tr);
			if (!anm) {
				ok &= !anim_key(solid, "panelOpacity");
				ok &= !anim_key(translucent,
				                "translucentVisibility");
			} else if (prev_op != want_op) {
				id pa = anim_key(solid, "panelOpacity");
				id ta = anim_key(translucent,
				                 "translucentVisibility");

				ok &= (pa != nil);
				ok &= ((ta != nil) == (want_tr == 0.0f));
			}
		}
		check_that(ok, "3x2x2x2 opacity transition matrix (mode x "
		               "covered x animate x active) satisfies all "
		               "invariants");
	}
	mkd_panel_bg_clear(bg);
}

static void
mat4_mul(const double a[4][4], const double b[4][4], double out[4][4])
{
	int i, j, k;

	for (i = 0; i < 4; i++) {
		for (j = 0; j < 4; j++) {
			double sum = 0.0;

			for (k = 0; k < 4; k++)
				sum += a[i][k] * b[k][j];
			out[i][j] = sum;
		}
	}
}

/* Direct KWin 6.4 row-vector multiplication:
 * tex * (contMatrix * satMatrix * intMatrix). */
static int
contrast_matches_kwin(double c, double inten, double sat)
{
	static const double l[3] = { 0.2126, 0.7152, 0.0722 };
	double cont[4][4] = { { c, 0, 0, 0 },
	                      { 0, c, 0, 0 },
	                      { 0, 0, c, 0 },
	                      { (1.0 - c) * 0.5, (1.0 - c) * 0.5,
		                (1.0 - c) * 0.5, 1.0 } };
	double satm[4][4] = { { 0 } };
	double intm[4][4] = { { inten, 0, 0, 0 },
	                      { 0, inten, 0, 0 },
	                      { 0, 0, inten, 0 },
	                      { 0, 0, 0, 1.0 } };
	double cs[4][4], prod[4][4];
	struct mkd_color_matrix m;
	int row, col;

	for (row = 0; row < 3; row++)
		for (col = 0; col < 3; col++)
			satm[row][col] = (1.0 - sat) * l[row] +
			                 (row == col ? sat : 0.0);
	satm[3][3] = 1.0;
	mat4_mul(cont, satm, cs);
	mat4_mul(cs, intm, prod);
	m = mkd_panel_contrast_matrix(c, inten, sat);
	for (row = 0; row < 4; row++) {
		for (col = 0; col < 4; col++) {
			double ref = prod[col][row];
			double tol = 1e-5 * fmax(1.0, fabs(ref));

			if (fabs((double)m.m[row * 5 + col] - ref) > tol)
				return 0;
		}
		if (m.m[row * 5 + 4] != 0.0f)
			return 0;
	}
	return 1;
}

static void
contrast_and_zero_blur(id docked, const struct mkd_space_target *targets,
                       size_t ntargets, id host)
{
	static const struct {
		const char *name;
		double c, i, s;
	} cases[5] = {
		{ "identity (1, 1, 1)", 1.0, 1.0, 1.0 },
		{ "saturation-only (1, 1, 1.5)", 1.0, 1.0, 1.5 },
		{ "Sumac Night Molten Glass (0.9, 1.1, 1.4)", 0.9, 1.1, 1.4 },
		{ "Oxygen (0.3, 0.5, 1.9)", 0.3, 0.5, 1.9 },
		{ "Breeze Dark (0.2, 0.6, 10.0)", 0.2, 0.6, 10.0 },
	};
	char root[PATH_MAX], plasmarc[PATH_MAX];
	struct mkd_panel_bg *bg = mkd_panel_bg_new();
	id cfg, fx, backdrop, flist, f0, ftype;
	id ident1, ident2, ccfg;
	struct mkd_blur blur;
	struct mkd_color_matrix got, want;
	size_t ci;
	int match = 1, k;

	check_section("KDE 6.4 ContrastEffect matrix and blurStrength == 0");
	for (ci = 0; ci < TEST_LEN(cases); ci++)
		check_that(contrast_matches_kwin(cases[ci].c, cases[ci].i,
		                                 cases[ci].s),
		           cases[ci].name);
	/* Dense 5x5x5 contrast x intensity x saturation grid + identity. */
	{
		static const double g[5] = { 0.0, 0.3, 1.0, 1.5, 10.0 };
		struct mkd_color_matrix idm =
			mkd_panel_contrast_matrix(1.0, 1.0, 1.0);
		size_t gi, gj, gk;
		int grid_ok = 1, id_ok = 1, r, c;

		for (gi = 0; gi < 5; gi++)
			for (gj = 0; gj < 5; gj++)
				for (gk = 0; gk < 5; gk++)
					grid_ok &= contrast_matches_kwin(
						g[gi], g[gj], g[gk]);
		for (r = 0; r < 4; r++)
			for (c = 0; c < 5; c++)
				id_ok &= (fabs((double)idm.m[r * 5 + c] -
				               (r == c ? 1.0 : 0.0)) < 1e-6);
		check_that(grid_ok && id_ok,
		           "Dense 5x5x5 mkd_panel_contrast_matrix grid "
		           "matches KWin and preserves exact identity");
	}

	cfg = dict_copy(docked);
	mkd_put(cfg, "blurStrength", mkd_integer(0));
	mkd_put(cfg, "contrast", mkd_number(0.9));
	mkd_put(cfg, "intensity", mkd_number(1.1));
	mkd_put(cfg, "contrastSaturation", mkd_number(1.4));
	blur = mkd_surface_blur(cfg);
	check_that(mkd_panel_bg_validate(cfg) == nil && blur.strength == 0 &&
	                   mkd_panel_blur_sigma(blur.strength) == 0.0 &&
	                   blur.contrast.enabled &&
	                   fabs(blur.contrast.contrast - 0.9) < 1e-9 &&
	                   fabs(blur.contrast.intensity - 1.1) < 1e-9 &&
	                   fabs(blur.contrast.saturation - 1.4) < 1e-9,
	           "blurStrength 0 passes validation with sigma 0 and "
	           "numeric contrast overrides");
	check_that(bg_update(bg, cfg, targets, ntargets, arr1(host), NO, NULL),
	           "panel background configures with blurStrength 0 and "
	           "active contrast");
	fx = mkd_at(MID(mkd_panel_bg_content_in_panel(bg, host), "subviews"),
	             0);
	ident1 = MID(fx, "identifier");
	if (mkd_panel_material_owned(fx) &&
	    mkd_count(subs_of(MID(fx, "layer"))) == 1) {
		backdrop = mkd_at(subs_of(MID(fx, "layer")), 0);
		flist = MID(backdrop, "filters");
		f0 = mkd_count(flist) == 1 ? mkd_at(flist, 0) : nil;
		ftype = f0 ? MID(f0, "type") : nil;
		want = mkd_panel_contrast_matrix(0.9, 1.1, 1.4);
		if (f0) {
			got = MSG(struct mkd_color_matrix,
			          MSG1(id, f0, "valueForKey:", id,
			               STR("inputColorMatrix")),
			          "CAColorMatrixValue");
			for (k = 0; k < 20; k++)
				if (fabs(got.m[k] - want.m[k]) > 1e-5)
					match = 0;
		} else {
			match = 0;
		}
		check_that(
			mkd_count(flist) == 1 && mkd_kind(ftype, "NSString") &&
				!strcmp(MSG(const char *, ftype, "UTF8String"),
				        "colorMatrix") &&
				match,
			"blurStrength 0 omits gaussianBlur while keeping "
			"colorMatrix active");
	}
	mkd_put(cfg, "contrast", mkd_number(0.3));
	mkd_put(cfg, "intensity", mkd_number(0.5));
	mkd_put(cfg, "contrastSaturation", mkd_number(1.9));
	bg_update(bg, cfg, targets, ntargets, arr1(host), NO, NULL);
	ident2 = MID(fx, "identifier");
	check_that(ident1 && ident2 &&
	                   !MSG1(BOOL, ident1, "isEqual:", id, ident2),
	           "changing contrast changes effect.identifier for "
	           "reconfiguration");
	mkd_panel_bg_clear(bg);

	test_mkdtemp(root, sizeof(root), "mkd-bg-contrast");
	snprintf(plasmarc, sizeof(plasmarc), "%s/plasmarc", root);
	test_write_text(
		plasmarc,
		"[ContrastEffect]\nenabled=true\ncontrast=0.3\nintensity=0.5\n"
		"saturation=1.9\n");
	ccfg = dict1("panelAssets", STR(root));
	blur = mkd_surface_blur(ccfg);
	check_that(blur.contrast.enabled &&
	                   !mkd_panel_contrast_is_identity(blur.contrast),
	           "plasmarc [ContrastEffect] enables contrast by default");
	mkd_put(ccfg, "backgroundContrast", (id)kCFBooleanFalse);
	blur = mkd_surface_blur(ccfg);
	check_that(!blur.contrast.enabled &&
	                   mkd_panel_contrast_is_identity(blur.contrast),
	           "backgroundContrast: false disables [ContrastEffect] and "
	           "yields identity when saturation is unset");
	mkd_put(ccfg, "contrast", (id)kCFBooleanTrue);
	check_that(mkd_length(mkd_panel_bg_validate(ccfg)) > 0,
	           "boolean contrast: true is still rejected");
	mkd_put(ccfg, "contrast", mkd_number(0.9));
	mkd_put(ccfg, "intensity", mkd_number(1.1));
	mkd_put(ccfg, "contrastSaturation", mkd_number(1.4));
	blur = mkd_surface_blur(ccfg);
	check_that(mkd_surface_validate(ccfg) == NULL &&
	                   blur.contrast.enabled &&
	                   fabs(blur.contrast.contrast - 0.9) < 1e-9 &&
	                   fabs(blur.contrast.intensity - 1.1) < 1e-9 &&
	                   fabs(blur.contrast.saturation - 1.4) < 1e-9,
	           "numeric contrast/intensity/contrastSaturation overrides "
	           "work cleanly");
	test_rmtree(root);
}

static id
cov_window(CGRect frame, int level, double alpha)
{
	CGRect cg =
		CGRectMake(CGRectGetMinX(frame), 900 - CGRectGetMaxY(frame),
		           frame.size.width, frame.size.height);
	id d = dict_new();
	CFDictionaryRef bounds = CGRectCreateDictionaryRepresentation(cg);

	MV2(d, "setObject:forKey:", id, (id)bounds, id, (id)kCGWindowBounds);
	CFRelease(bounds);
	MV2(d, "setObject:forKey:", id, mkd_integer(level), id,
	    (id)kCGWindowLayer);
	MV2(d, "setObject:forKey:", id, mkd_number(alpha), id,
	    (id)kCGWindowAlpha);
	MV2(d, "setObject:forKey:", id, mkd_integer(getpid()), id,
	    (id)kCGWindowOwnerPID);
	return d;
}

static void
concurrent_window_queries(void)
{
	id panel = make_panel(CGRectMake(-1000, -1000, 320, 200), NO);
	uint32_t window = MSG(long, panel, "windowNumber");
	CGRect bounds[32], reference;
	CGRect *results = bounds;
	size_t i;
	int valid;

	dispatch_apply(TEST_LEN(bounds), DISPATCH_APPLY_AUTO, ^(size_t index) {
	  if (!mkd_window_bounds(window, &results[index]))
		  results[index] = CGRectNull;
	});
	/* An unordered panel can legitimately have zero layout bounds. */
	valid = mkd_window_bounds(window, &reference);
	for (i = 0; valid && i < TEST_LEN(bounds); i++)
		if (CGRectIsNull(bounds[i]) ||
		    !CGRectEqualToRect(reference, bounds[i]))
			valid = 0;
	check_that(valid, "Concurrent first queries return the same offscreen "
	                  "window bounds");
	MV(panel, "close");
}

static void
coverage(void)
{
	CGRect screen = CGRectMake(0, 0, 1440, 900);
	CGRect region = CGRectMake(0, 875, 1440, 24);
	id ordinary = cov_window(CGRectMake(0, 200, 1440, 680), 0, 1);
	id panel = make_panel(CGRectMake(100, 100, 400, 300), NO);
	id tile = cov_window(region, 0, 1);

	check_section("Coverage: the panel moved 1 pt in from its edge "
	              "(panelview.cpp:812-830, Panel.qml:120)");
	check_that(CGRectEqualToRect(
			   mkd_coverage_region(CGRectMake(0, 876, 1440, 24),
			                        screen, "top", 1),
			   region),
	           "a top panel's region is 1 pt lower");
	check_that(CGRectEqualToRect(
			   mkd_coverage_region(CGRectMake(0, 0, 1440, 24),
			                        screen, "bottom", 1),
			   CGRectMake(0, 1, 1440, 24)),
	           "a bottom panel's region is 1 pt higher");
	check_that(mkd_windows_cover((CFArrayRef)arr1(ordinary), region, 900),
	           "an ordinary window reaching the region covers the panel, "
	           "even our own");
	MV2(tile, "setObject:forKey:", id,
	    mkd_integer(MSG(long, panel, "windowNumber")), id,
	    (id)kCGWindowNumber);
	check_that(!mkd_window_covers((CFDictionaryRef)tile, region, 900),
	           "A minimize tile over the panel does not move the layout "
	           "frame");
	MV(panel, "close");
	check_that(
		!mkd_windows_cover((CFArrayRef)arr1(cov_window(
					    region, MKD_PANEL_BG_LEVEL, 1)),
		                    region, 900),
		"windows above layer 0 do not count");
	check_that(
		!mkd_windows_cover((CFArrayRef)arr1(cov_window(region, 0, 0)),
		                    region, 900),
		"transparent windows do not count");
	check_that(!mkd_windows_cover(
			   (CFArrayRef)arr1(cov_window(
				   CGRectMake(0, 20, 600, 400), 0, 1)),
			   region, 900),
	           "distant windows do not count");
	check_that(!mkd_windows_cover(NULL, region, 900) &&
	                   !mkd_windows_cover((CFArrayRef)arr1(ordinary),
	                                       CGRectZero, 900),
	           "no snapshot or an empty region never covers");
}

static void
snapshot_ordering(id docked, const struct mkd_space_target *targets,
                  size_t ntargets, id host)
{
	struct mkd_panel_bg *bg = mkd_panel_bg_new();
	id cfg;

	cfg = dict_copy(docked);
	mkd_put(cfg, "opacityMode", STR("opaque"));
	bg_update(bg, cfg, targets, ntargets, arr1(host), YES, NULL);
	query_window = host;
	query_before = get_frame(host);
	coverage_queries = 0;
	query_ordered = 1;
	cfg = dict_copy(docked);
	mkd_put(cfg, "opacityMode", STR("adaptive"));
	mkd_put(cfg, "thickness", mkd_integer(32));
	bg_update(bg, cfg, targets, ntargets, arr1(host), YES, NULL);
	check_that(coverage_queries == 1 && query_ordered &&
	                   !CGRectEqualToRect(get_frame(host), query_before),
	           "One adaptive snapshot precedes the background's own "
	           "window mutations");
	query_before = get_frame(host);
	coverage_queries = 0;
	cfg = dict_copy(docked);
	mkd_put(cfg, "opacityMode", STR("adaptive"));
	bg_update(bg, cfg, targets, ntargets, arr1(host), NO, NULL);
	check_that(coverage_queries == 0,
	           "Host animation updates acquire no background snapshot");
	mkd_put(cfg, "panelCovered", (id)kCFBooleanFalse);
	bg_update(bg, cfg, targets, ntargets, arr1(host), YES, NULL);
	check_that(coverage_queries == 0,
	           "Pinned coverage acquires no snapshot");
	query_window = nil;
	mkd_panel_bg_clear(bg);
}

static void
backdrop_gating(id docked, const struct mkd_space_target *targets, id host)
{
	struct mkd_panel_bg *bg = mkd_panel_bg_new();
	id cfg, art, fx, bd, layers, opaque;

	check_section("Backdrop and mask compaction gating");
	cfg = dict_copy(docked);
	mkd_put(cfg, "opacityMode", STR("translucent"));
	bg_update(bg, cfg, targets, 1, arr1(host), YES, NULL);
	layers = layers_of(bg, host);
	opaque = mkd_at(layers, MKD_PANEL_BG_SHADOW_LAYERS + 1);
	check_that(!mkd_count(subs_of(opaque)),
	           "Translucent mode skips loading opaque frame sublayers");

	cfg = dict_copy(docked);
	mkd_put(cfg, "opacityMode", STR("adaptive"));
	mkd_put(cfg, "panelCovered", (id)kCFBooleanFalse);
	bg_update(bg, cfg, targets, 1, arr1(host), YES, NULL);
	art = mkd_panel_bg_content_in_panel(bg, host);
	fx = mkd_at(MID(art, "subviews"), 0);
	bd = mkd_at(MID(MID(fx, "layer"), "sublayers"), 0);
	check_that(mkd_kind(bd, "CABackdropLayer") &&
	                   MSG(BOOL, bd, "isEnabled") && !is_hid(fx),
	           "Adaptive uncovered mode enables backdrop layer and view");

	cfg = dict_copy(docked);
	mkd_put(cfg, "opacityMode", STR("opaque"));
	bg_apply(bg, cfg, nil, nil, NULL, NO);
	check_that(MSG(BOOL, bd, "isEnabled") && !is_hid(fx),
	           "Oxygen translucent solid artwork keeps backdrop enabled "
	           "when docked/opaque");

	mkd_panel_bg_set_visible(host, NO);
	check_that(!MSG(BOOL, bd, "isEnabled") && is_hid(fx),
	           "Off-space or hidden panel disables backdrop layer");

	mkd_panel_bg_set_visible(host, YES);
	check_that(MSG(BOOL, bd, "isEnabled") && !is_hid(fx),
	           "Returning to visible space re-enables translucent "
	           "backdrop");
	mkd_panel_bg_clear(bg);

	/* Verify a truly opaque solid theme (alpha == 255 everywhere) still
	 * disables the backdrop when settled opaque. */
	{
		static const char *const parts[18] = {
			"north-center",          "north-top",
			"north-bottom",          "north-left",
			"north-right",           "north-topleft",
			"north-topright",        "north-bottomleft",
			"north-bottomright",     "mask-north-center",
			"mask-north-top",        "mask-north-bottom",
			"mask-north-left",       "mask-north-right",
			"mask-north-topleft",    "mask-north-topright",
			"mask-north-bottomleft", "mask-north-bottomright"
		};
		unsigned char trans[4] = { 30, 30, 30, 140 };
		unsigned char solid_px[4] = { 30, 30, 30, 255 };
		unsigned char mask_px[4] = { 255, 255, 255, 255 };
		char root[PATH_MAX], sdir[PATH_MAX], p[PATH_MAX];
		FILE *fp;
		size_t i;

		test_mkdtemp(root, sizeof(root), "mkd-solid-opq");
		snprintf(sdir, sizeof(sdir), "%s/solid", root);
		CHECK(mkdir(sdir, 0755) == 0);
		for (i = 0; i < 2; i++) {
			const char *d = i ? sdir : root;
			size_t k;
			snprintf(p, sizeof(p), "%s/pieces.tsv", d);
			CHECK((fp = fopen(p, "w")) != NULL);
			fprintf(fp, "frame\tnorth\t0\nmargins\tnorth\t6\t6\t6"
			            "\t6\n");
			for (k = 0; k < TEST_LEN(parts); k++)
				fprintf(fp, "%s\t8\t8\n", parts[k]);
			fclose(fp);
			for (k = 0; k < TEST_LEN(parts); k++) {
				unsigned char *px =
					!strncmp(parts[k], "mask-", 5) ?
						mask_px :
						(i ? solid_px : trans);
				snprintf(p, sizeof(p), "%s/%s.png", d,
				         parts[k]);
				write_png_rgba(p, 8, 8, px, px, 0);
			}
		}
		cfg = dict_copy(docked);
		mkd_put(cfg, "panelAssets", STR(root));
		mkd_put(cfg, "opacityMode", STR("adaptive"));
		mkd_put(cfg, "panelCovered", (id)kCFBooleanFalse);
		bg_update(bg, cfg, targets, 1, arr1(host), YES, NULL);
		art = mkd_panel_bg_content_in_panel(bg, host);
		fx = mkd_at(MID(art, "subviews"), 0);
		bd = mkd_at(MID(MID(fx, "layer"), "sublayers"), 0);
		check_that(MSG(BOOL, bd, "isEnabled") && !is_hid(fx),
		           "Opaque-capable theme enables backdrop while "
		           "uncovered");

		mkd_put(cfg, "opacityMode", STR("opaque"));
		bg_apply(bg, cfg, nil, nil, NULL, NO);
		check_that(!MSG(BOOL, bd, "isEnabled") && is_hid(fx),
		           "Truly opaque solid artwork disables backdrop "
		           "layer and hides effect view");

		mkd_panel_bg_set_visible(host, YES);
		check_that(!MSG(BOOL, bd, "isEnabled") && is_hid(fx),
		           "Visible notification keeps backdrop disabled "
		           "while truly opaque");

		mkd_put(cfg, "opacityMode", STR("translucent"));
		bg_apply(bg, cfg, nil, nil, NULL, NO);
		check_that(MSG(BOOL, bd, "isEnabled") && !is_hid(fx),
		           "Switching back to translucent re-enables backdrop "
		           "immediately");
		mkd_panel_bg_clear(bg);
		test_rmtree(root);
	}
}

static void
mask_compaction_1d(const char *directory)
{
	char root[PATH_MAX], p[PATH_MAX], err[256] = "";
	unsigned char white[4] = { 255, 255, 255, 255 };
	FILE *fp;
	struct mkd_frame_assets *fa;
	const struct mkd_frame_piece *mp;
	CGImageRef sm;
	static const char *const parts[18] = {
		"south-center",          "south-top",
		"south-bottom",          "south-left",
		"south-right",           "south-topleft",
		"south-topright",        "south-bottomleft",
		"south-bottomright",     "mask-south-center",
		"mask-south-top",        "mask-south-bottom",
		"mask-south-left",       "mask-south-right",
		"mask-south-topleft",    "mask-south-topright",
		"mask-south-bottomleft", "mask-south-bottomright"
	};
	size_t i;

	test_mkdtemp(root, sizeof(root), "mkd-1dmask");
	snprintf(p, sizeof(p), "%s/pieces.tsv", root);
	CHECK((fp = fopen(p, "w")) != NULL);
	fprintf(fp, "frame\tsouth\t1\nmargins\tsouth\t6\t6\t6\t6\n");
	for (i = 0; i < TEST_LEN(parts); i++)
		fprintf(fp, "%s\t8\t8\n", parts[i]);
	fclose(fp);
	for (i = 0; i < TEST_LEN(parts); i++) {
		snprintf(p, sizeof(p), "%s/%s.png", root, parts[i]);
		write_png_rgba(p, 8, 8, white, white, 0);
	}
	fa = mkd_frame_assets_open_side(root, "south", err, sizeof(err));
	mp = fa ? mkd_frame_assets_find(fa, "mask-south-bottom") : NULL;
	sm = mkd_panel_stretch_mask(root, "bottom", MKD_PANEL_BOTTOM, 400,
	                             48, 2.0, err, sizeof(err));
	check_that(mp && mp->image && CGImageGetBitsPerPixel(mp->image) == 8 &&
	                   CGImageGetWidth(mp->image) == 1 &&
	                   CGImageGetHeight(mp->image) == 1 && sm &&
	                   CGImageGetWidth(sm) == 1 &&
	                   CGImageGetHeight(sm) == 1,
	           "Uniform pieces and docked masks collapse to 1x1 8-bit "
	           "alpha");
	if (sm)
		CGImageRelease(sm);
	if (fa)
		mkd_frame_assets_close(fa);
	test_rmtree(root);

	fa = mkd_frame_assets_open_side(directory, "north", err, sizeof(err));
	mp = fa ? mkd_frame_assets_find(fa, "mask-north-bottom") : NULL;
	check_that(mp && mp->image && CGImageGetBitsPerPixel(mp->image) == 8 &&
	                   CGImageGetWidth(mp->image) == 2048 &&
	                   CGImageGetHeight(mp->image) == 2,
	           "Oxygen 16-bit mask-north-bottom compacts to 2048x2 8-bit "
	           "alpha");
	if (fa)
		mkd_frame_assets_close(fa);
}

static void
fullscreen_never_floats(id docked, const struct mkd_space_target *targets,
                        id host)
{
	struct mkd_panel_bg *bg = mkd_panel_bg_new();
	id screen = targets[0].screen;
	id host2 = make_panel(CGRectMake(0, 0, 400, 48), YES);
	struct mkd_space_target two[2], alt[2];
	CGRect sf = get_frame(screen);
	double hostile[2] = { 1.0, 1.0 };
	double mid[2] = { 0.5, 1.0 };
	double high[2] = { 1.0, 0.75 };
	int integ;

	check_section(
		"Fullscreen never floats (integrated and non-integrated)");
	two[0] = targets[0];
	two[0].fullscreen = 0;
	two[1] = targets[0];
	two[1].space += 1;
	two[1].parent += 1;
	two[1].fullscreen = 1;
	(void)alt;

	for (integ = 0; integ <= 1; integ++) {
		id cfg = dict_copy(docked), pcfg, fl, subs;
		struct mkd_surface sfor, sbg;
		CGRect pf, bf;
		struct panel_bg_slot *slot;

		mkd_put(cfg, "floating", (id)kCFBooleanTrue);
		mkd_put(cfg, "integrated",
		         integ ? (id)kCFBooleanTrue : (id)kCFBooleanFalse);
		mkd_put(cfg, "floatingness", mkd_number(1.0));
		mkd_panel_bg_set_floatingness(1.0);
		sfor = mkd_surface_for(cfg, sf, 1, 1.0);
		sbg = mkd_panel_bg_surface(cfg, screen, YES);
		pcfg = mkd_panel_bg_presentation_config(cfg, YES);
		check_that(sfor.geometry.frame.x == 0 &&
		                   sfor.geometry.frame.y == 0 &&
		                   sfor.geometry.frame.w ==
		                           (int)lround(sf.size.width) &&
		                   sfor.borders == MKD_PANEL_BOTTOM &&
		                   sbg.geometry.frame.x == 0 &&
		                   sbg.geometry.frame.y == 0 &&
		                   sbg.geometry.frame.w ==
		                           (int)lround(sf.size.width) &&
		                   sbg.borders == MKD_PANEL_BOTTOM &&
		                   !mkd_flag(mkd_get(pcfg, "floating")) &&
		                   mkd_double(mkd_get(
					   pcfg, "floatingness")) == 0.0,
		           integ ? "Integrated fullscreen surface and "
		                   "presentation config stay docked" :
		                   "Non-integrated fullscreen surface and "
		                   "presentation config stay docked");

		mkd_panel_bg_set_poses(bg, hostile, 2);
		check_that(bg_update(bg, cfg, two, 2, arr2(host, host2), NO,
		                     NULL),
		           "Background updates desktop + fullscreen pair with "
		           "hostile poses");
		bg_poses(bg, mid, 2);
		bg_poses(bg, high, 2);
		pf = mkd_panel_bg_panel_frame(bg, 1);
		bf = mkd_panel_bg_base_frame(bg, 1);
		fl = mkd_at(layers_of(bg, host2),
		             MKD_PANEL_BG_SHADOW_LAYERS);
		subs = subs_of(fl);
		slot = &bg->slots[1];
		check_that(
			slot->fullscreen == 1 && slot->floating == 0 &&
				slot->pose == 0.0 &&
				slot->config.floating == 0 &&
				slot->config.floatingness == 0.0 &&
				pf.origin.x == 0.0 &&
				pf.size.width == sf.size.width &&
				bf.size.height == 48.0 + 8.0 &&
				is_hid(mkd_at(subs, MKD_FRAME_TOP)) &&
				is_hid(mkd_at(subs, MKD_FRAME_LEFT)) &&
				is_hid(mkd_at(subs, MKD_FRAME_RIGHT)) &&
				is_hid(mkd_at(subs, MKD_FRAME_TOPLEFT)) &&
				is_hid(mkd_at(subs, MKD_FRAME_TOPRIGHT)) &&
				is_hid(mkd_at(subs, MKD_FRAME_BOTTOMLEFT)) &&
				is_hid(mkd_at(subs,
				               MKD_FRAME_BOTTOMRIGHT)) &&
				!is_hid(mkd_at(subs, MKD_FRAME_BOTTOM)) &&
				get_frame(mkd_at(subs, MKD_FRAME_BOTTOM))
						.size.width == sf.size.width,
			integ ? "Integrated fullscreen slot keeps full width, "
				"x == 0, pose == 0 and no floating borders" :
				"Non-integrated fullscreen slot keeps full "
				"width, x == 0, pose == 0 and no floating "
				"borders");
		mkd_panel_bg_clear(bg);
	}
	MV(host2, "close");
}

static void
font_resolution(void)
{
	id cfg, f, def_f;
	const char *nm;

	def_f = MSG1(id, CLS("NSFont"), "menuBarFontOfSize:", CGFloat, 14.0);
	cfg = dict1("fontSize", mkd_number(14.0));
	mkd_put(cfg, "font", STR(""));
	mkd_put(cfg, "useThemeFont", (id)kCFBooleanFalse);
	check_that(!mkd_surface_validate(cfg),
	           "empty font with useThemeFont=false validates");
	f = mkd_surface_font(cfg);
	check_that(
		f && mkd_eq(f, def_f),
		"default empty font resolves to Apple native menu bar font");

	mkd_put(cfg, "useThemeFont", STR("bad"));
	check_that(mkd_surface_validate(cfg) != NULL,
	           "non-boolean useThemeFont is rejected by validation");

	cfg = dict1("fontSize", mkd_number(15.0));
	mkd_put(cfg, "font", STR("Helvetica"));
	mkd_put(cfg, "useThemeFont", (id)kCFBooleanTrue);
	mkd_put(cfg, "themeFont", STR("Courier"));
	f = mkd_surface_font(cfg);
	nm = f ? mkd_utf8(MID(f, "fontName")) : NULL;
	check_that(f && nm && strstr(nm, "Helvetica") &&
	                   fabs(MD(f, "pointSize") - 15.0) < 0.01,
	           "explicit font takes precedence over useThemeFont");

	cfg = dict1("fontSize", mkd_number(13.0));
	mkd_put(cfg, "font", STR(""));
	mkd_put(cfg, "useThemeFont", (id)kCFBooleanTrue);
	mkd_put(cfg, "themeFont", STR("Courier"));
	f = mkd_surface_font(cfg);
	nm = f ? mkd_utf8(MID(f, "fontName")) : NULL;
	check_that(f && nm && strstr(nm, "Courier") &&
	                   fabs(MD(f, "pointSize") - 13.0) < 0.01,
	           "useThemeFont uses themeFont when explicit font is empty");

	cfg = dict1("fontSize", mkd_number(14.0));
	mkd_put(cfg, "font", STR(""));
	mkd_put(cfg, "useThemeFont", (id)kCFBooleanTrue);
	mkd_put(cfg, "themeFont", STR("NonExistentThemeFontXYZ"));
	mkd_put(cfg, "theme", STR("unknown-custom-theme"));
	f = mkd_surface_font(cfg);
	check_that(f != nil && fabs(MD(f, "pointSize") - 14.0) < 0.01,
	           "uninstalled themeFont falls back cleanly");
}

struct mat_parameters {
	long long material, blending;
	double radius;
	unsigned char flags[8];
};

static unsigned mat_native_calls, mat_providers_dead, mat_resources_dead;
static char mat_resource_key;

static void
mat_destroy_provider(id self, SEL cmd)
{
	struct objc_super super = { self, class_getSuperclass(
						  object_getClass(self)) };

	mat_providers_dead++;
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super, cmd);
}

static void
mat_destroy_resource(id self, SEL cmd)
{
	struct objc_super super = { self, class_getSuperclass(
						  object_getClass(self)) };

	mat_resources_dead++;
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super, cmd);
}

static void
mat_watch_resource(id object)
{
	Class sentinel = objc_getClass("MKDMaterialBgSentinel");
	id value;

	if (!sentinel) {
		sentinel = objc_allocateClassPair(objc_getClass("NSObject"),
		                                  "MKDMaterialBgSentinel", 0);
		CHECK(sentinel &&
		      class_addMethod(sentinel, sel_registerName("dealloc"),
		                      (IMP)mat_destroy_resource, "v16@0:8"));
		objc_registerClassPair(sentinel);
	}
	value = MSG(id, (id)sentinel, "new");
	objc_setAssociatedObject(object, &mat_resource_key, value,
	                         OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	MSG(void, value, "release");
}

static id
mat_native_make(id self, SEL cmd, struct mat_parameters parameters,
                id appearance)
{
	(void)self;
	(void)cmd;
	(void)parameters;
	(void)appearance;
	mat_native_calls++;
	return nil;
}

static id
mat_only_backdrop(id view)
{
	id root = MSG(id, view, "layer");
	id children = MSG(id, root, "sublayers"), backdrop;

	CHECK(MSG(unsigned long, children, "count") == 1);
	backdrop = MSG1(id, children, "objectAtIndex:", unsigned long, 0);
	CHECK(!strcmp(object_getClassName(backdrop), "CABackdropLayer") &&
	      !MSG(BOOL, backdrop, "isHidden") &&
	      MSG(BOOL, backdrop, "windowServerAware") &&
	      !strcmp(MSG(const char *, MSG(id, backdrop, "groupName"),
	                  "UTF8String"),
	              "NSCGSWindowBehindWindowCaptureBackdropGroup") &&
	      !strcmp(MSG(const char *, MSG(id, backdrop, "groupNamespace"),
	                  "UTF8String"),
	              "hostingNamespacedContext"));
	return backdrop;
}

static void
owned_material(void)
{
	static const char *const classes[3] = {
		"NSVisualEffectViewCoreUIImpl",
		"NSVisualEffectViewColorMatrixImpl",
		"NSVisualEffectViewDesignLibraryImpl"
	};
	struct mkd_contrast sat150 = { 1, 1.0, 1.0, 1.5 };
	struct mkd_contrast oxygen = { 1, 0.3, 0.5, 1.9 };
	struct mkd_contrast off = { 0, 1.0, 1.0, 1.0 };
	Method methods[3];
	IMP originals[3];
	void *pool;
	id view, stock, backdrop, list, appearance, image, owner, flt;
	CGColorSpaceRef colors;
	CGContextRef context;
	CGImageRef mask;
	CGRect frame;
	unsigned i, blend, state, app_i;

	check_section("Owned NSVisualEffectView material (2x2x2 Cartesian)");
	mat_native_calls = 0;
	mat_providers_dead = 0;
	mat_resources_dead = 0;

	pool = objc_autoreleasePoolPush();
	stock = MSG(id, CLS("NSVisualEffectView"), "new");
	MSG1(void, stock, "setWantsLayer:", BOOL, YES);
	MSG(void, stock, "updateLayer");
	CHECK(!mkd_panel_material_install(stock));
	MSG(void, stock, "release");

	for (i = 0; i < 3; i++) {
		methods[i] = class_getInstanceMethod(
			objc_getClass(classes[i]),
			sel_registerName("makeMaterialLayerWithParameters:"
			                 "appearance:"));
		CHECK(methods[i]);
		originals[i] = method_setImplementation(methods[i],
		                                        (IMP)mat_native_make);
	}
	view = MSG(id, CLS("NSVisualEffectView"), "new");
	CHECK(mkd_panel_material_install(view) &&
	      mkd_panel_material_install(view) &&
	      mkd_panel_material_owned(view));
	owner = object_getIvar(
		view, class_getInstanceVariable(
			      objc_getClass("NSVisualEffectView"), "_impl"));
	CHECK(class_addMethod(object_getClass(owner),
	                      sel_registerName("dealloc"),
	                      (IMP)mat_destroy_provider, "v16@0:8"));
	MSG1(void, view, "setWantsLayer:", BOOL, YES);
	CHECK(mkd_panel_material_configure(view, 5, sat150, NULL,
	                                   CGSizeMake(120, 48), 1));
	MSG(void, view, "updateLayer");
	backdrop = mat_only_backdrop(view);
	mat_watch_resource(backdrop);
	list = MSG(id, backdrop, "filters");
	CHECK(MSG(unsigned long, list, "count") == 2);
	flt = MSG1(id, list, "objectAtIndex:", unsigned long, 0);
	CHECK(!strcmp(MSG(const char *, MSG(id, flt, "type"), "UTF8String"),
	              "gaussianBlur") &&
	      !strcmp(MSG(const char *, MSG(id, flt, "name"), "UTF8String"),
	              "makde.panel.kawase"));
	CHECK(mkd_panel_material_configure(view, 5, sat150, NULL,
	                                   CGSizeMake(120, 48), 1) &&
	      MSG(id, backdrop, "filters") == list);

	colors = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
	context = CGBitmapContextCreate(NULL, 20, 20, 8, 80, colors,
	                                kCGImageAlphaPremultipliedLast);
	CGColorSpaceRelease(colors);
	CHECK(context);
	CGContextSetRGBFillColor(context, 1, 1, 1, 1);
	CGContextFillRect(context, CGRectMake(0, 0, 10, 20));
	mask = CGBitmapContextCreateImage(context);
	CGContextRelease(context);
	image = MSG2(id, MSG(id, CLS("NSImage"), "alloc"),
	             "initWithCGImage:size:", CGImageRef, mask, CGSize,
	             CGSizeMake(20, 20));
	MSG1(void, view, "setMaskImage:", id, image);
	MSG(void, image, "release");

	/* Exhaustive 2x2x2 (blending x state x appearance) Cartesian sweep. */
	i = 0;
	for (blend = 0; blend < 2; blend++) {
		for (state = 0; state < 2; state++) {
			for (app_i = 0; app_i < 2; app_i++) {
				frame = CGRectMake(0, 0, 120 + i, 48 + i);
				MSG1(void, view, "setFrame:", CGRect, frame);
				MSG1(void, view, "setBlendingMode:", long,
				     (long)blend);
				MSG1(void, view, "setState:", long,
				     (long)state);
				appearance = MSG1(
					id, CLS("NSAppearance"),
					"appearanceNamed:", id,
					STR(app_i ? "NSAppearanceNameDarkAqu"
					            "a" :
					            "NSAppearanceNameAqua"));
				MSG1(void, view, "setAppearance:", id,
				     appearance);
				MSG(void, view, "_resetImplIfNeeded");
				CHECK(mkd_panel_material_configure(
					view, 5, sat150, mask, frame.size, 1));
				MSG(void, view, "updateLayer");
				CHECK(mkd_panel_material_owned(view) &&
				      mat_only_backdrop(view) == backdrop &&
				      MSG(id, backdrop, "filters") == list &&
				      CGRectEqualToRect(
					      MSG(CGRect, backdrop, "frame"),
					      frame) &&
				      MSG(id, backdrop, "mask"));
				i++;
			}
		}
	}
	mat_watch_resource(MSG(id, backdrop, "mask"));
	CHECK(mkd_panel_material_configure(view, 0, oxygen, NULL,
	                                   CGSizeMake(120, 48), 1));
	list = MSG(id, backdrop, "filters");
	CHECK(MSG(unsigned long, list, "count") == 1);
	flt = MSG1(id, list, "objectAtIndex:", unsigned long, 0);
	CHECK(!strcmp(MSG(const char *, MSG(id, flt, "type"), "UTF8String"),
	              "colorMatrix"));
	CHECK(mkd_panel_material_configure(view, 5, off, NULL,
	                                   CGSizeMake(120, 48), 1));
	list = MSG(id, backdrop, "filters");
	CHECK(MSG(unsigned long, list, "count") == 1);
	flt = MSG1(id, list, "objectAtIndex:", unsigned long, 0);
	CHECK(!strcmp(MSG(const char *, MSG(id, flt, "type"), "UTF8String"),
	              "gaussianBlur") &&
	      !strcmp(MSG(const char *, MSG(id, flt, "name"), "UTF8String"),
	              "makde.panel.kawase"));
	CHECK(!mat_native_calls &&
	      mkd_panel_material_configure(view, 0, off, NULL,
	                                   CGSizeMake(120, 48), 1) &&
	      !MSG(unsigned long, MSG(id, backdrop, "filters"), "count"));
	MSG(void, view, "release");
	for (i = 0; i < 3; i++)
		method_setImplementation(methods[i], originals[i]);
	MSG(void, CLS("CATransaction"), "flush");
	objc_autoreleasePoolPop(pool);
	/* Synchronous flush + zero-wait drain instead of 10ms polling. */
	for (i = 0; i < 4 && mat_resources_dead < 2; i++) {
		pool = objc_autoreleasePoolPush();
		MSG(void, CLS("CATransaction"), "flush");
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.0, true);
		objc_autoreleasePoolPop(pool);
	}
	check_that(mat_providers_dead == 1 && mat_resources_dead == 2 &&
	                   !mat_native_calls,
	           "Owned material survives 2x2x2 blending/state/appearance "
	           "and frees provider + backdrop + mask synchronously");

	pool = objc_autoreleasePoolPush();
	view = MSG(id, CLS("NSVisualEffectView"), "new");
	CHECK(mkd_panel_material_install(view));
	CHECK(mkd_panel_material_configure(view, 5, sat150, mask,
	                                   CGSizeMake(140, 48), 1));
	CHECK(MSG(id, view, "layer") != nil);
	backdrop = mat_only_backdrop(view);
	CHECK(CGRectEqualToRect(MSG(CGRect, backdrop, "frame"),
	                        CGRectMake(0, 0, 140, 48)));
	CHECK(mkd_panel_material_configure(view, 5, sat150, mask,
	                                   CGSizeMake(220, 56), 1));
	CHECK(CGRectEqualToRect(MSG(CGRect, backdrop, "frame"),
	                        CGRectMake(0, 0, 220, 56)));
	CHECK(CGRectEqualToRect(
		MSG(CGRect, MSG(id, backdrop, "mask"), "frame"),
		CGRectMake(0, 0, 220, 56)));
	CHECK(mkd_panel_material_configure(view, 5, sat150, NULL,
	                                   CGSizeMake(180, 48), 1));
	CHECK(!MSG(id, backdrop, "mask") &&
	      CGRectEqualToRect(MSG(CGRect, backdrop, "frame"),
	                        CGRectMake(0, 0, 180, 48)));
	CGImageRelease(mask);
	MSG(void, view, "release");
	objc_autoreleasePoolPop(pool);
	check_that(
		mat_providers_dead == 2,
		"Owned material resizes backdrop/mask and disposes cleanly");
}

static CGFloat synth_screen_scale = 2.0;

static CGRect
synth_screen_frame(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	return CGRectMake(0.0, 0.0, 160.0, 900.0);
}

static CGFloat
synth_screen_backing_scale(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	return synth_screen_scale;
}

static id
make_synth_screen(CGFloat scale)
{
	static Class cls;

	synth_screen_scale = scale > 0.0 ? scale : 2.0;
	if (!cls) {
		cls = objc_allocateClassPair(objc_getClass("NSObject"),
		                             "MKDBgSynthScreen_", 0);
		CHECK(cls != Nil);
		CHECK(class_addMethod(cls, sel_registerName("frame"),
		                      (IMP)synth_screen_frame,
		                      "{CGRect={CGPoint=dd}{CGSize=dd}}@:"));
		CHECK(class_addMethod(cls,
		                      sel_registerName("backingScaleFactor"),
		                      (IMP)synth_screen_backing_scale, "d@:"));
		objc_registerClassPair(cls);
	}
	return MID(MID((id)cls, "alloc"), "init");
}

static void
write_test_png(const char *path, size_t w, size_t h, int gradient,
               unsigned char r, unsigned char g, unsigned char b,
               unsigned char a)
{
	unsigned char *px = calloc(w * h, 4);
	CGContextRef ctx;
	CGImageRef img;
	size_t x, y;

	CHECK(px != NULL);
	for (y = 0; y < h; y++) {
		unsigned char rv =
			gradient ? (unsigned char)((y * 255) / h) : r;
		for (x = 0; x < w; x++) {
			size_t o = (y * w + x) * 4;
			px[o + 0] = rv;
			px[o + 1] = g;
			px[o + 2] = b;
			px[o + 3] = a;
		}
	}
	ctx = mkd_image_rgba_ctx(px, w, h);
	CHECK(ctx != NULL);
	img = CGBitmapContextCreateImage(ctx);
	CGContextRelease(ctx);
	free(px);
	CHECK(img != NULL && mkd_image_write_png(img, path) == 0);
	CGImageRelease(img);
}

static void
task_frame_rounding_and_composed(const char *root_dir)
{
	static const char *const names[5] = { "center", "top", "bottom",
	                                      "left", "right" };
	static const size_t pw[5] = { 16, 16, 16, 2, 2 };
	static const size_t ph[5] = { 96, 2, 2, 96, 96 };
	char tasks_dir[PATH_MAX], tmpdir[PATH_MAX], path[PATH_MAX], err[256];
	struct mkd_frame_assets *ta, *ca;
	const struct mkd_frame_piece *cp;
	CGImageRef img, img_md1;
	unsigned char *px, *px1;
	size_t w = 0, h = 0, x, i;
	unsigned peak67 = 0, max8 = 0, peak45 = 0, max6 = 0;
	FILE *fp;

	check_section("Frame border rounding & composed borders");
	CHECK(snprintf(tasks_dir, sizeof(tasks_dir), "%s/build/assets/tasks",
	               root_dir) < (int)sizeof(tasks_dir));
	ta = mkd_frame_assets_open(tasks_dir, err, sizeof(err));
	CHECK(ta != NULL);

	/* Oxygen north-minimized @2x: y=6..7 glint >= 163, y=8 == 0. */
	img = mkd_frame_assets_render_borders(ta, "north-minimized", 44, 48,
	                                      2.0, MKD_BORDER_ALL, err,
	                                      sizeof(err));
	CHECK(img != NULL);
	px = mkd_image_pixels(img, &w, &h);
	CHECK(px != NULL && w == 88 && h == 96);
	for (x = 0; x < w; x++) {
		unsigned a6 = px[(6 * w + x) * 4 + 3];
		unsigned a7 = px[(7 * w + x) * 4 + 3];
		unsigned a8 = px[(8 * w + x) * 4 + 3];
		if (a6 > peak67)
			peak67 = a6;
		if (a7 > peak67)
			peak67 = a7;
		if (a8 > max8)
			max8 = a8;
	}
	free(px);
	CGImageRelease(img);
	check_that(peak67 >= 163 && max8 == 0,
	           "Oxygen north-minimized @2x has y=6..7 peak >= 163 and "
	           "y=8 alpha == 0");

	/* Oxygen north-normal @2x: y=4..5 glint >= 176, y=6 == 0. */
	img = mkd_frame_assets_render_borders(ta, "north-normal", 44, 48, 2.0,
	                                      MKD_BORDER_ALL, err,
	                                      sizeof(err));
	CHECK(img != NULL);
	px = mkd_image_pixels(img, &w, &h);
	CHECK(px != NULL && w == 88 && h == 96);
	for (x = 0; x < w; x++) {
		unsigned a4 = px[(4 * w + x) * 4 + 3];
		unsigned a5 = px[(5 * w + x) * 4 + 3];
		unsigned a6 = px[(6 * w + x) * 4 + 3];
		if (a4 > peak45)
			peak45 = a4;
		if (a5 > peak45)
			peak45 = a5;
		if (a6 > max6)
			max6 = a6;
	}
	free(px);
	CGImageRelease(img);
	mkd_frame_assets_close(ta);
	check_that(peak45 >= 176 && max6 == 0,
	           "Oxygen north-normal @2x has y=4..5 peak >= 176 and "
	           "y=6 alpha == 0");

	/* Composed tasks/tabbar frame via md=2 and center cap 128 (> 64). */
	test_mkdtemp(tmpdir, sizeof(tmpdir), "mkd-comp-frame");
	CHECK(snprintf(path, sizeof(path), "%s/pieces.tsv", tmpdir) <
	      (int)sizeof(path));
	fp = fopen(path, "w");
	CHECK(fp != NULL);
	fputs("frame\tnorth-active-tab\t1\n", fp);
	for (i = 0; i < 5; i++) {
		fprintf(fp, "north-active-tab-%s\t%zu\t%zu\n", names[i], pw[i],
		        ph[i]);
		CHECK(snprintf(path, sizeof(path),
		               "%s/north-active-tab-%s.png", tmpdir,
		               names[i]) < (int)sizeof(path));
		if (i == 0)
			write_test_png(path, pw[i], ph[i], 1, 200, 40, 40,
			               255);
		else
			write_test_png(path, pw[i], ph[i], 0, 0, 0, 0, 0);
		fprintf(fp, "mask-north-active-tab-%s\t%zu\t%zu\n", names[i],
		        pw[i], ph[i]);
		CHECK(snprintf(path, sizeof(path),
		               "%s/mask-north-active-tab-%s.png", tmpdir,
		               names[i]) < (int)sizeof(path));
		write_test_png(path, pw[i], ph[i], 0, 255, 255, 255,
		               i == 1 ? 0 : 255);
	}
	fclose(fp);
	ca = mkd_frame_assets_open(tmpdir, err, sizeof(err));
	CHECK(ca != NULL && mkd_frame_assets_composed(ca, "north-active-tab"));
	cp = mkd_frame_assets_find(ca, "north-active-tab-center");
	check_that(cp != NULL && cp->image != NULL &&
	                   CGImageGetHeight(cp->image) == 96,
	           "non-tiled center piece height 96 survives 128px cap");
	img = mkd_frame_assets_render_borders(ca, "north-active-tab", 32, 96,
	                                      1.0, MKD_BORDER_ALL, err,
	                                      sizeof(err));
	img_md1 = mkd_frame_assets_render_frame(ca, "north-active-tab", 32, 96,
	                                        1.0, MKD_BORDER_ALL, err,
	                                        sizeof(err));
	CHECK(img != NULL && img_md1 != NULL);
	px = mkd_image_pixels(img, &w, &h);
	px1 = mkd_image_pixels(img_md1, &w, &h);
	CHECK(px != NULL && px1 != NULL && w == 32 && h == 96);
	/* Top masked-out row y=0 is transparent under md=2; middle row y=48
	 * is opaque; left border x=0 is filled by masked center under md=2
	 * whereas md=1 overwrote it with transparent border piece. */
	check_that(px[(0 * w + 16) * 4 + 3] == 0 &&
	                   px[(48 * w + 16) * 4 + 3] == 255 &&
	                   px[(48 * w + 0) * 4 + 3] == 255 &&
	                   px1[(48 * w + 0) * 4 + 3] == 0,
	           "mkd_frame_assets_render_borders clips composed center to "
	           "mask and draws borders over it");
	free(px);
	free(px1);
	CGImageRelease(img);
	CGImageRelease(img_md1);
	mkd_frame_assets_close(ca);
	for (i = 0; i < 5; i++) {
		snprintf(path, sizeof(path), "%s/north-active-tab-%s.png",
		         tmpdir, names[i]);
		unlink(path);
		snprintf(path, sizeof(path), "%s/mask-north-active-tab-%s.png",
		         tmpdir, names[i]);
		unlink(path);
	}
	snprintf(path, sizeof(path), "%s/pieces.tsv", tmpdir);
	unlink(path);
	rmdir(tmpdir);
}

static int
run_panel_background(const char *root_dir)
{
	void *pool = objc_autoreleasePoolPush();
	char cwd[PATH_MAX], assets_path[PATH_MAX];
	struct mkd_space_target targets[1] = { { 0 } };
	id docked, screens, first_screen, synth_screen, host, root, tasks;
	CGFloat scale = 2.0;
	int status;

	if (!root_dir || !*root_dir) {
		CHECK(getcwd(cwd, sizeof(cwd)) != NULL);
		root_dir = cwd;
	}
	CHECK(snprintf(assets_path, sizeof(assets_path),
	               "%s/build/assets/panel",
	               root_dir) < (int)sizeof(assets_path));
	docked = dict1("panelAssets", STR(assets_path));
	mkd_put(docked, "location", STR("top"));
	mkd_put(docked, "thickness", mkd_integer(48));
	mkd_put(docked, "blurStrength", mkd_integer(5));

	concurrent_window_queries();
	screens = MID(CLS("NSScreen"), "screens");
	first_screen = mkd_count(screens) ? mkd_at(screens, 0) : nil;
	if (first_screen) {
		scale = MSG(CGFloat, first_screen, "backingScaleFactor");
		check_that(mkd_coverage_primary_height() ==
		                   CGRectGetMaxY(get_frame(first_screen)),
		           "C coverage reference matches the primary Cocoa "
		           "screen");
	}
	space_opacity();
	mask_storage(assets_path);
	synth_screen = make_synth_screen(scale);
	targets[0] =
		(struct mkd_space_target){ synth_screen,
		                           CGRectMake(0.0, 0.0, 160.0, 900.0),
		                           1,
		                           1001,
		                           1001,
		                           0 };
	host = make_panel(CGRectMake(0, 0, 160, 48), YES);
	MV1(host, "setIdentifier:", id, STR("makde.panel"));
	root = MID(host, "contentView");
	tasks = MSG1(id, MID(CLS("NSView"), "alloc"), "initWithFrame:", CGRect,
	             MSG(CGRect, root, "bounds"));
	MV1(root, "addSubview:", id, tasks);
	CFRelease(tasks);

	validation(docked);
	font_resolution();
	snapshot_ordering(docked, targets, 1, host);
	backdrop_gating(docked, targets, host);
	fullscreen_never_floats(docked, targets, host);
	mask_compaction_1d(assets_path);
	composition(docked, targets, 1, host, root, tasks);
	nine_slice_and_tiling(assets_path, targets, host);
	animation(docked, targets, 1, host);
	opacity(docked, targets, 1, host);
	contrast_and_zero_blur(docked, targets, 1, host);
	owned_material();
	coverage();
	task_frame_rounding_and_composed(root_dir);

	MV(host, "close");
	CFRelease(synth_screen);
	png_cache_clear();
	mkd_panel_cache_clear();
	status = check_finish("Panel background");
	objc_autoreleasePoolPop(pool);
	return status;
}

int
test_panel_background(const char *root)
{
	return run_panel_background(root);
}

__attribute__((weak)) int
main(void)
{
	void *pool = objc_autoreleasePoolPush();
	int status;

	MSG1(BOOL, MC("NSApplication", "sharedApplication"),
	     "setActivationPolicy:", long, 2);
	status = run_panel_background(NULL);
	objc_autoreleasePoolPop(pool);
	return status;
}
