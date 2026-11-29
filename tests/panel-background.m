#define TEST_APPKIT
#include "helpers.h"
#include <math.h>
#include "../src/dock/frame.h"
#include "../src/image.h"
#include "../src/menubar/window-coverage.h"

static NSWindow *queryWindow;
static NSRect queryBefore;
static unsigned coverageQueries;
static int queryOrdered = 1;

static CFArrayRef observeCoverage(CFDictionaryRef config) {
	if (queryWindow && mak4_coverage_needed(config)) {
		coverageQueries++;
		queryOrdered &= NSEqualRects(queryWindow.frame, queryBefore);
	}
	return mak4_background_coverage(config);
}

#define mak4_background_coverage observeCoverage
#import "../src/menubar/panel-background.m"
#undef mak4_background_coverage
#include "check.h"

static void mask_storage(const char *directory) {
	char err[512] = "";
	struct mak4_frame_assets *assets = mak4_frame_assets_open(directory, err, sizeof(err));
	const char *sides[] = {"north", "south"}; double scales[] = {1.0, 2.0};
	int coverage = 1, frames = 1, compact = 1;
	if (!assets) { fprintf(stderr, "open assets failed: %s\n", err); exit(1); }
	for (size_t si = 0; si < 2; si++) {
		const char *side = sides[si], *loc = !strcmp(side, "south") ? "bottom" : "top";
		for (size_t sci = 0; sci < 2; sci++)
			for (unsigned borders = 0; borders < 16; borders++) {
				double scale = scales[sci];
				CGImageRef refMask = mak4_frame_assets_render_mask(assets, side, 128, 48, scale, borders, err, sizeof(err));
				CGImageRef mask = mak4_panel_mask(directory, loc, borders, 128, 48, scale, err, sizeof(err));
				size_t rw = 0, rh = 0, mw = 0, mh = 0, ew = 0, eh = 0, aw = 0, ah = 0;
				unsigned char *expected = mak4_image_pixels(refMask, &rw, &rh), *actual = mak4_image_pixels(mask, &mw, &mh);
				CGImageRef refFrame = mak4_frame_assets_render_borders(assets, side, 128, 48, scale, borders, err, sizeof(err));
				CGImageRef image = mak4_panel_image(directory, loc, borders, 128, 48, scale, err, sizeof(err));
				unsigned char *epx = mak4_image_pixels(refFrame, &ew, &eh), *apx = mak4_image_pixels(image, &aw, &ah);
				if (expected && actual && rw == mw && rh == mh) {
					for (size_t i = 3; i < rw * rh * 4; i += 4) coverage &= (expected[i] == actual[i]);
				} else coverage = 0;
				compact &= (CGImageGetBitsPerPixel(mask) == 8 && CGImageGetBytesPerRow(mask) == CGImageGetWidth(mask));
				free(expected); free(actual); CGImageRelease(refMask); CGImageRelease(mask);
				frames &= (epx && apx && ew == aw && eh == ah && memcmp(epx, apx, ew * eh * 4) == 0);
				free(epx); free(apx); CGImageRelease(refFrame); CGImageRelease(image);
			}
	}
	mak4_frame_assets_close(assets);
	check_that(compact, "Panel masks use one byte per pixel instead of four");
	check_that(coverage, "Alpha-only masks preserve all 64 side/scale/border combinations");
	check_that(frames, "Alpha-only masking preserves composed panel frame pixels exactly");
}

static NSDictionary *merged(NSDictionary *base, NSDictionary *extra) {
	NSMutableDictionary *out = [base mutableCopy]; [out addEntriesFromDictionary:extra]; return out;
}
static NSArray<CALayer *> *layersOf(MAK4PanelBackground *bg, NSPanel *host) {
	return [bg contentInPanel:host].subviews.lastObject.layer.sublayers;
}

static void space_opacity(void) {
	CALayer *translucent = [CALayer layer], *opaque = [CALayer layer], *first, *second;
	MAK4PanelBackground *background = [MAK4PanelBackground new];
	uint64_t spaces[] = {41, 42};
	NSDictionary *config = @{@"opacityMode": @"adaptive", @"floating": @YES};
	__block NSUInteger calls = 0;
	opaque.opacity = 0;
	mak4_panel_bg_animate_opacity(translucent, opaque, 1, YES);
	check_that([opaque animationForKey:@"panelOpacity"] != nil && ![translucent animationForKey:@"translucentVisibility"],
	    "Coverage changes animate opacity within a Space");
	mak4_panel_bg_animate_opacity(translucent, opaque, 0, NO);
	check_that(opaque.opacity == 0 && translucent.opacity == 1 && ![opaque animationForKey:@"panelOpacity"] &&
	    ![translucent animationForKey:@"translucentVisibility"], "Entering a desktop clears stale opacity animations immediately");
	for (size_t si = 0; si < 2; si++) {
		NSPanel *panel = [[NSPanel alloc] initWithContentRect:NSMakeRect(0, 0, 64, 24)
		    styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:YES];
		NSView *artwork = [[NSView alloc] initWithFrame:panel.contentView.bounds], *overlay = [[NSView alloc] initWithFrame:artwork.bounds];
		NSMutableArray *layers = [NSMutableArray new]; struct mak4_space_target t = {0};
		panel.releasedWhenClosed = NO; artwork.identifier = @"mak4.panel-artwork"; overlay.wantsLayer = YES;
		for (unsigned i = 0; i < MAK4_PANEL_BG_SHADOW_LAYERS + 2; i++) [layers addObject:[CALayer layer]];
		overlay.layer.sublayers = layers; [artwork addSubview:overlay]; [panel.contentView addSubview:artwork];
		[background.windows addObject:panel]; [background.regions addObject:[NSValue valueWithRect:artwork.bounds]];
		t.space = spaces[si]; [background addTarget:&t];
	}
	[background applyAppearance:config coverage:nil indices:nil covered:^BOOL(NSRect r, uint64_t s) { (void)r; calls++; return s == 41; } animate:NO];
	first = layersOf(background, background.windows[0])[MAK4_PANEL_BG_SHADOW_LAYERS + 1];
	second = layersOf(background, background.windows[1])[MAK4_PANEL_BG_SHADOW_LAYERS + 1];
	check_that(calls == 2 && first.opacity == 1 && second.opacity == 0, "Each Space resolves opacity from its own coverage");
	calls = 0;
	[background applyAppearance:config coverage:nil indices:[NSIndexSet indexSetWithIndex:1]
	    covered:^BOOL(NSRect r, uint64_t s) { (void)r; (void)s; calls++; return YES; } animate:NO];
	check_that(calls == 1 && first.opacity == 1 && second.opacity == 1, "Updating the destination preserves the inactive Space's opacity");
	[background clear];
}

static void validation(NSDictionary *docked) {
	NSArray *invalids = @[
		@{@"edge": @"top"}, @{@"height": @24}, @{@"panelStyle": @"frame"}, @{@"location": @"left"}, @{@"floating": @1},
		@{@"blurStrength": @0}, @{@"blurStrength": @16}, @{@"contrast": @YES}, @{@"saturation": @99}, @{@"noiseStrength": @15},
		@{@"thickness": @-1}, @{@"panelAssets": @"/nonexistent/mak4-panel"}, @{@"opacityMode": @"opacity"}, @{@"panelCovered": @"yes"}
	];
	int refused = 1; const char *fontError;
	check_section("Configuration");
	check_that(mak4_panel_bg_validate(docked) == nil, "the docked panel configuration is accepted");
	for (NSDictionary *invalid in invalids) refused &= (mak4_panel_bg_validate(invalid).length > 0);
	check_that(refused, "legacy keys, wrong types, out-of-range values and missing assets are refused");
	for (NSString *key in @[@"panelAssets", @"backgroundOwner"]) {
		NSString *expected = [NSString stringWithFormat:@"ERROR: invalid %@.\n", key];
		for (id value in @[@1, @[], @""]) {
			NSDictionary *config = @{@"integrated": @YES, key: value};
			const char *error = mak4_surface_validate(config);
			check_that(error && [@(error) isEqual:expected], "shared validation rejects a malformed artwork field");
			for (int menu = 0; menu < 2; menu++) {
				error = mak4_surface_validate_owner(config, menu);
				check_that(error && [@(error) isEqual:expected], "both owners preserve artwork diagnostics");
			}
		}
	}
	check_that(!mak4_surface_validate_owner(@{@"integrated": @YES}, 0), "a status owner can start without artwork");
	check_that(!mak4_surface_validate_owner(@{@"integrated": @YES}, 1), "a menu owner can start without artwork");
	check_that(!mak4_surface_validate_owner(@{@"integrated": @YES, @"font": @1}, 0), "status owners do not require menu fonts");
	fontError = mak4_surface_validate_owner(@{@"integrated": @YES, @"font": @1}, 1);
	check_that(fontError && !strcmp(fontError, "ERROR: invalid font.\n"), "menu owners preserve the font check");
	for (int menu = 0; menu < 2; menu++) {
		const char *error = mak4_surface_validate_owner(@[], menu);
		check_that(error && !strcmp(error, "ERROR: missing or invalid bar.json.\n"), "invalid JSON containers are refused");
		error = mak4_surface_validate_owner(@{@"panelAssets": @"/nonexistent/mak4-panel"}, menu);
		check_that(error && !strcmp(error, "ERROR: panel: unreadable panel assets.\n"), "unreadable artwork is refused before integration checks");
	}
}

static void composition(NSDictionary *docked, const struct mak4_space_target *targets,
    size_t ntargets, NSPanel *host, NSView *root, NSView *tasks) {
	MAK4PanelBackground *background = [MAK4PanelBackground new];
	NSScreen *screen = targets[0].screen;
	struct mak4_surface s = mak4_panel_bg_surface(docked, screen, NO);
	NSView *artwork; NSArray<CALayer *> *layers; CALayer *frame, *opaque, *bottom = nil;
	NSUInteger tiles = 0; CGImageRef shown;
	check_section("Composition inside the host window (48 pt docked)");
	[background updateWithConfig:docked targets:targets count:ntargets hosts:@[host] updateAppearance:YES error:nil];
	artwork = [background contentInPanel:host];
	check_that(background.windows.count == 1 && background.windows[0] == host, "no window other than the host is allocated");
	check_that(host.contentView == root && tasks.superview == root && artwork.superview == root, "artwork joins the host's content view");
	check_that(root.subviews.firstObject == artwork, "artwork is below the task content");
	check_that(NSEqualRects(host.frame, NSMakeRect(NSMinX(s.window), NSMinY(s.window) - 8, NSWidth(s.window), NSHeight(s.window) + 8)),
	    "host frame is the panel plus the 8 pt shadow margin below it");
	check_equal_ull(s.borders, MAK4_PANEL_BOTTOM, "docked full-width panel draws only its bottom border");
	layers = layersOf(background, host);
	frame = layers[MAK4_PANEL_BG_SHADOW_LAYERS]; opaque = layers[MAK4_PANEL_BG_SHADOW_LAYERS + 1];
	check_that(NSEqualRects(frame.frame, NSMakeRect(0, 8, NSWidth(s.window), 48)), "frame layer sits above the shadow band");
	check_that(NSEqualRects(opaque.frame, frame.frame) && opaque.contents, "the opaque panel frame is stacked over it");
	for (NSUInteger t = 0; t < MAK4_PANEL_BG_SHADOW_LAYERS; t++) if (!layers[t].hidden) { tiles++; bottom = layers[t]; }
	check_that(tiles == 1 && NSEqualRects(bottom.frame, NSMakeRect(0, 0, NSWidth(s.window), 16)) && bottom.contents,
	    "the shadow is one 16 pt bottom tile, half under the panel");
	shown = (__bridge CGImageRef)frame.contents;
	check_that(shown != NULL, "the frame layer receives panel artwork");
	check_that(CGImageGetWidth(shown) == (size_t)(NSWidth(s.frame) * screen.backingScaleFactor) &&
	    CGImageGetHeight(shown) == (size_t)(48 * screen.backingScaleFactor), "the image is at the display's pixel size");
	[background updateWithConfig:@{@"location": @"top", @"thickness": @48, @"background": @[@1, @0, @0]}
	    targets:targets count:ntargets hosts:@[host] updateAppearance:YES error:nil];
	frame = layersOf(background, host)[MAK4_PANEL_BG_SHADOW_LAYERS];
	check_that(!frame.contents && frame.backgroundColor, "without panel assets the frame is the configured colour");
	[background clear];
	check_that(tasks.superview == root && root.subviews.count == 1 && !background.windows.count, "clear() removes only the artwork");
}

static void animation(NSDictionary *docked, const struct mak4_space_target *targets, size_t ntargets, NSPanel *host) {
	MAK4PanelBackground *background = [MAK4PanelBackground new];
	NSMutableDictionary *config = [merged(docked, @{@"integrated": @YES, @"floating": @YES}) mutableCopy];
	NSScreen *screen = targets[0].screen; NSRect envelope, rf, rd, rfs;
	int fixed = 1, thickness = 1, smooth = 1, cached = 1, immediate = 1;
	NSDictionary *blurCfg = merged(config, @{@"blurStrength": @5});
	NSVisualEffectView *fx; CALayer *backdrop, *frameLayer;
	CGImageRef floatingImg = NULL, dockedImg = NULL;
	size_t bytesBefore = 0, entriesBefore = 0, bytesMid = 0, entriesMid = 0;
	static const double poses[] = {0.85, 0.63, 0.5, 0.37, 0.15};
	double zero = 0.0;
	NSString *err = nil;

	check_section("Floating animation (continuous GPU poses 1.0 -> 0.0)");
	mak4_panel_cache_clear(); [background prepare:config]; mak4_panel_bg_set_floatingness(1.0);
	[background updateWithConfig:config targets:targets count:ntargets hosts:@[host] updateAppearance:YES error:nil];
	envelope = host.frame;
	frameLayer = layersOf(background, host)[MAK4_PANEL_BG_SHADOW_LAYERS];
	floatingImg = (__bridge CGImageRef)frameLayer.contents;
	check_that(floatingImg &&
	    CGImageGetWidth(floatingImg) == (size_t)llround(NSWidth(frameLayer.frame) * screen.backingScaleFactor) &&
	    CGImageGetHeight(floatingImg) == (size_t)llround(48 * screen.backingScaleFactor) &&
	    CGRectEqualToRect(frameLayer.contentsCenter, CGRectMake(0, 0, 1, 1)),
	    "Floating endpoint publishes artwork at display pixel size without stretching");
	mak4_panel_cache_usage(&bytesBefore, &entriesBefore);

	for (size_t pi = 0; pi < TEST_LEN(poses); pi++) {
		double p = poses[pi], expectedW = NSWidth(screen.frame) - 2.0 * MAK4_PANEL_FLOATING_GAP * p;
		check_that([background updatePoses:&p count:1], "updatePoses updates continuous pose");
		fixed &= NSEqualRects(host.frame, envelope);
		thickness &= (NSHeight(frameLayer.frame) == 48);
		smooth &= fabs(NSWidth(frameLayer.frame) - expectedW) < 1e-6;
		cached &= ((__bridge CGImageRef)frameLayer.contents == floatingImg) &&
		    (CGRectGetWidth(frameLayer.contentsCenter) < 1.0);
	}
	mak4_panel_cache_usage(&bytesMid, &entriesMid);
	check_that(fixed, "the host window frame stays fixed while docking");
	check_that(thickness, "the body stays 48 pt for every continuous pose");
	check_that(smooth, "continuous poses interpolate panel width sub-pixel smoothly");
	check_that(cached && entriesMid == entriesBefore && bytesMid == bytesBefore,
	    "Intermediate GPU poses reuse floating endpoint artwork with 3-slice contentsCenter and zero CPU raster growth");
	check_that([background updatePoses:&zero count:1], "updatePoses settles at docked pose 0.0");
	dockedImg = (__bridge CGImageRef)frameLayer.contents;
	check_that(dockedImg && dockedImg != floatingImg &&
	    CGImageGetWidth(dockedImg) == (size_t)llround(NSWidth(screen.frame) * screen.backingScaleFactor) &&
	    CGRectEqualToRect(frameLayer.contentsCenter, CGRectMake(0, 0, 1, 1)),
	    "Docked endpoint switches to full-width artwork with unit contentsCenter");
	check_that(![background updateWithConfig:config targets:targets count:1 hosts:@[] updateAppearance:NO error:&err] &&
	    err.length > 0, "Mismatched host/target counts fail cleanly without NSCAssert");
	mak4_panel_bg_set_floatingness(1.0); rf = mak4_panel_bg_coverage_region(config, screen, NO);
	mak4_panel_bg_set_floatingness(0.0); rd = mak4_panel_bg_coverage_region(config, screen, NO);
	rfs = mak4_panel_bg_coverage_region(config, screen, YES);
	check_that(NSEqualRects(rf, rd) && NSMaxY(screen.frame) - NSMinY(rd) == 65.0 &&
	    [background.regions[0] rectValue].size.height == rf.size.height &&
	    NSEqualRects([background.regions[0] rectValue], rf) && NSMaxY(screen.frame) - NSMinY(rfs) == 49.0,
	    "Coverage region stays canonical 65 pt across desktop poses and 49 pt in fullscreen");
	mak4_panel_bg_set_floatingness(1.0); [background clear];
	[background updateWithConfig:blurCfg targets:targets count:ntargets hosts:@[host] updateAppearance:NO error:nil];
	fx = (NSVisualEffectView *)[background contentInPanel:host].subviews.firstObject;
	check_that(fx.wantsLayer && fx.layer != nil, "Panel effect view becomes layer-backed immediately on installation");
	if (mak4_panel_material_owned(fx) && fx.layer.sublayers.count == 1) {
		double mid = 0.5;
		backdrop = fx.layer.sublayers.firstObject;
		immediate &= NSEqualSizes(backdrop.frame.size, fx.frame.size);
		[background updatePoses:&mid count:1];
		immediate &= NSEqualSizes(backdrop.frame.size, fx.frame.size) &&
		    (!backdrop.mask || NSEqualSizes(backdrop.mask.frame.size, fx.frame.size));
		[background updatePoses:&zero count:1];
		immediate &= NSEqualSizes(backdrop.frame.size, fx.frame.size) &&
		    (!backdrop.mask || NSEqualSizes(backdrop.mask.frame.size, fx.frame.size));
		check_that(immediate, "Backdrop and mask layers resize synchronously with continuous panel poses");
	}
	mak4_panel_bg_set_floatingness(1.0); [background clear];
}

static float opaque_opacity(MAK4PanelBackground *bg, NSDictionary *base, NSDictionary *extra,
    const struct mak4_space_target *targets, size_t ntargets, NSPanel *host) {
	[bg updateWithConfig:merged(base, extra) targets:targets count:ntargets hosts:@[host] updateAppearance:YES error:nil];
	return layersOf(bg, host)[MAK4_PANEL_BG_SHADOW_LAYERS + 1].opacity;
}

static void opacity(NSDictionary *docked, const struct mak4_space_target *targets, size_t ntargets, NSPanel *host) {
	MAK4PanelBackground *background = [MAK4PanelBackground new];
	NSArray<CALayer *> *layers; CALayer *translucent, *solid;
	CAKeyframeAnimation *hold; CAAnimation *fade; __block uint64_t evaluated = 0;
	check_section("panelOpacity (Panel.qml:196-214); panelCovered pins the covered state");
	check_that(opaque_opacity(background, docked, @{@"panelCovered": @NO}, targets, ntargets, host) == 0.f, "adaptive, uncovered: translucent");
	check_that(opaque_opacity(background, docked, @{@"panelCovered": @YES}, targets, ntargets, host) == 1.f, "adaptive, covered: opaque");
	layers = layersOf(background, host);
	translucent = layers[MAK4_PANEL_BG_SHADOW_LAYERS]; solid = layers[MAK4_PANEL_BG_SHADOW_LAYERS + 1];
	check_that(translucent.opacity == 0.f, "settled opaque stops painting the translucent frame");
	hold = (CAKeyframeAnimation *)[translucent animationForKey:@"translucentVisibility"];
	check_that([hold.calculationMode isEqual:kCAAnimationDiscrete] && [hold.values isEqual:@[@1, @0]] && fabs(hold.duration - 0.2) < 1e-9,
	    "the translucent frame is held visible until the 200 ms fade ends");
	fade = [solid animationForKey:@"panelOpacity"];
	[background applyAppearance:merged(docked, @{@"panelCovered": @YES})];
	check_that(fade && [solid animationForKey:@"panelOpacity"] == fade && [translucent animationForKey:@"translucentVisibility"] == hold,
	    "an unchanged appearance does not restart the fade");
	check_that(opaque_opacity(background, docked, @{@"panelCovered": @NO}, targets, ntargets, host) == 0 &&
	    translucent.opacity == 1 && ![translucent animationForKey:@"translucentVisibility"], "fading back shows the translucent frame at once");
	[background applyAppearance:merged(docked, @{@"panelCovered": @YES}) coverage:nil indices:nil covered:nil animate:NO];
	check_that(solid.opacity == 1 && translucent.opacity == 0 && ![solid animationForKey:@"panelOpacity"] &&
	    ![translucent animationForKey:@"translucentVisibility"], "Space changes settle both frame layers without a cross-Space fade");
	[background applyAppearance:merged(docked, @{@"panelCovered": @NO}) coverage:nil indices:NSIndexSet.indexSet covered:nil animate:NO];
	check_that(solid.opacity == 1, "Inactive Space appearance is retained");
	[background applyAppearance:docked coverage:nil indices:nil covered:^BOOL(NSRect r, uint64_t s) { (void)r; evaluated = s; return NO; } animate:NO];
	check_that(evaluated == targets[0].space && solid.opacity == 0 && translucent.opacity == 1,
	    "Coverage uses the panel's own Space and clears opacity immediately");
	check_that(opaque_opacity(background, docked, @{@"opacityMode": @"opaque"}, targets, ntargets, host) == 1.f, "opaque mode is opaque");
	check_that(opaque_opacity(background, docked, @{@"opacityMode": @"translucent", @"panelCovered": @YES}, targets, ntargets, host) == 0.f,
	    "translucent mode ignores covering");
	[background clear];
}

static void saturation(void) {
	struct mak4_color_matrix m = mak4_panel_saturation_matrix(1.5);
	check_section("KWin blur colorTransformMatrix(Saturation / 100, 1.0), default Saturation 150");
	check_that(fabs(m.m[0] - (1.5 - 0.5 * .2126)) < 1e-6 && fabs(m.m[1] - (-0.5 * .7152)) < 1e-6, "m[0], m[1] = (1 - 1.5) x luma + 1.5 on the diagonal");
	check_that(m.m[3] == 0 && m.m[4] == 0 && m.m[18] == 1 && m.m[19] == 0, "contrast 1.0: no translation; alpha passes through");
	check_that(fabs(m.m[0] + m.m[1] + m.m[2] - 1) < 1e-6, "grey stays grey: each colour row sums to 1");
}

static NSDictionary *cov_window(NSRect frame, int level, double alpha) {
	CGRect cg = CGRectMake(NSMinX(frame), 900 - NSMaxY(frame), NSWidth(frame), NSHeight(frame));
	return @{(__bridge NSString *)kCGWindowBounds: (__bridge_transfer NSDictionary *)CGRectCreateDictionaryRepresentation(cg),
	    (__bridge NSString *)kCGWindowLayer: @(level), (__bridge NSString *)kCGWindowAlpha: @(alpha), (__bridge NSString *)kCGWindowOwnerPID: @(getpid())};
}

static void coverage(void) {
	NSRect screen = NSMakeRect(0, 0, 1440, 900), region = NSMakeRect(0, 875, 1440, 24);
	NSDictionary *ordinary = cov_window(NSMakeRect(0, 200, 1440, 680), 0, 1);
	check_section("Coverage: the panel moved 1 pt in from its edge (panelview.cpp:812-830, Panel.qml:120)");
	check_that(NSEqualRects(NSRectFromCGRect(mak4_coverage_region(CGRectMake(0, 876, 1440, 24), NSRectToCGRect(screen), "top", 1)), region),
	    "a top panel's region is 1 pt lower");
	check_that(mak4_windows_cover((__bridge CFArrayRef)@[ordinary], NSRectToCGRect(region), 900),
	    "an ordinary window reaching the region covers the panel, even our own");
	check_that(!mak4_windows_cover((__bridge CFArrayRef)@[cov_window(region, MAK4_PANEL_BG_LEVEL, 1)], NSRectToCGRect(region), 900),
	    "windows above layer 0 do not count");
	check_that(!mak4_windows_cover((__bridge CFArrayRef)@[cov_window(region, 0, 0)], NSRectToCGRect(region), 900), "transparent windows do not count");
	check_that(!mak4_windows_cover((__bridge CFArrayRef)@[cov_window(NSMakeRect(0, 20, 600, 400), 0, 1)], NSRectToCGRect(region), 900),
	    "distant windows do not count");
	check_that(!mak4_windows_cover(NULL, NSRectToCGRect(region), 900) &&
	    !mak4_windows_cover((__bridge CFArrayRef)@[ordinary], NSRectToCGRect(NSZeroRect), 900), "no snapshot or an empty region never covers");
}

static void snapshot_ordering(NSDictionary *docked, const struct mak4_space_target *targets, size_t ntargets, NSPanel *host) {
	MAK4PanelBackground *background = [MAK4PanelBackground new];
	[background updateWithConfig:merged(docked, @{@"opacityMode": @"opaque"}) targets:targets count:ntargets hosts:@[host] updateAppearance:YES error:nil];
	queryWindow = host; queryBefore = host.frame; coverageQueries = 0; queryOrdered = 1;
	[background updateWithConfig:merged(docked, @{@"opacityMode": @"adaptive", @"thickness": @32}) targets:targets count:ntargets hosts:@[host] updateAppearance:YES error:nil];
	check_that(coverageQueries == 1 && queryOrdered && !NSEqualRects(host.frame, queryBefore), "One adaptive snapshot precedes the background's own window mutations");
	queryBefore = host.frame; coverageQueries = 0;
	[background updateWithConfig:merged(docked, @{@"opacityMode": @"adaptive"}) targets:targets count:ntargets hosts:@[host] updateAppearance:NO error:nil];
	check_that(coverageQueries == 0, "Host animation updates acquire no background snapshot");
	[background updateWithConfig:merged(docked, @{@"opacityMode": @"adaptive", @"panelCovered": @NO}) targets:targets count:ntargets hosts:@[host] updateAppearance:YES error:nil];
	check_that(coverageQueries == 0, "Pinned coverage acquires no snapshot");
	queryWindow = nil; [background clear];
}

int main(void) {
	@autoreleasepool {
		NSString *assets = [NSFileManager.defaultManager.currentDirectoryPath stringByAppendingPathComponent:@"assets/panel"];
		NSDictionary *docked = @{@"panelAssets": assets, @"location": @"top", @"thickness": @48, @"blurStrength": @5};
		struct mak4_space_target targets[64] = {0}; size_t ntargets; NSPanel *host; NSView *root, *tasks;
		[NSApplication sharedApplication];
		check_that(mak4_coverage_primary_height() == NSMaxY(NSScreen.screens.firstObject.frame), "C coverage reference matches the primary Cocoa screen");
		[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
		space_opacity(); mask_storage(assets.fileSystemRepresentation);
		ntargets = mak4_space_targets(nil, targets, TEST_LEN(targets));
		if (!ntargets) { puts("SKIP: no native menu Space"); return 2; }
		targets[0].fullscreen = 0;
		host = [[NSPanel alloc] initWithContentRect:NSMakeRect(0, 0, 400, 48)
		    styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO];
		host.releasedWhenClosed = NO; host.identifier = @"mak4.panel";
		root = host.contentView; tasks = [[NSView alloc] initWithFrame:root.bounds]; [root addSubview:tasks];
		validation(docked); snapshot_ordering(docked, targets, 1, host); composition(docked, targets, 1, host, root, tasks);
		animation(docked, targets, 1, host); opacity(docked, targets, 1, host); saturation(); coverage();
		[host close]; mak4_panel_cache_clear();
		return check_finish("Panel background");
	}
}
