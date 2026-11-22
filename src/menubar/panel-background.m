/* Plasma artwork inside the panel host's windows, below its applets. */
#import "panel-background.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "mask-image.h"
#include "panel-appearance.h"
#include "panel-blur.h"
#include "panel-image.h"
#include "panel-material.h"
#include "panel-theme.h"
#include "raster-cache.h"
#include "raster-policy.h"
#include "window-coverage.h"

static BOOL bg_docked = NO;
static double bg_floatingness = 1.0;

BOOL mak4_panel_bg_docked(void) { return bg_docked; }
void mak4_panel_bg_set_docked(BOOL docked) { bg_docked = docked; }
double mak4_panel_bg_floatingness(void) { return bg_floatingness; }
void mak4_panel_bg_set_floatingness(double floatingness) {
	bg_floatingness = floatingness;
}

static NSString *
assets_path(NSDictionary *config)
{
	id v = config[@"panelAssets"];
	return [v isKindOfClass:NSString.class] ? v : nil;
}

static NSString *
opaque_assets_path(NSDictionary *config)
{
	NSString *path = assets_path(config);
	return path ? [path stringByAppendingPathComponent:@"solid"] : nil;
}

const char *
mak4_panel_bg_location(NSDictionary *config)
{
	return [config[@"location"] isEqual:@"bottom"] ? "bottom" : "top";
}

NSColor *
mak4_panel_bg_color(NSDictionary *config)
{
	return mak4_surface_color(config[@"background"],
	    [NSColor colorWithSRGBRed:0.16 green:0.18 blue:0.20 alpha:1]);
}

struct mak4_panel_insets
mak4_panel_bg_fixed_margins(NSDictionary *config, NSString **error)
{
	struct mak4_panel_insets out = {0, 0, 0, 0};
	NSString *path = assets_path(config);
	double m[4] = {0, 0, 0, 0};
	char errbuf[256] = "";

	if (path && !mak4_panel_margins_err(path.UTF8String,
	    mak4_panel_bg_location(config), m, errbuf, sizeof(errbuf))) {
		if (error)
			*error = @(errbuf);
		return out;
	}
	out.left = (int)lround(m[0]);
	out.top = (int)lround(m[1]);
	out.right = (int)lround(m[2]);
	out.bottom = (int)lround(m[3]);
	return out;
}

NSDictionary *
mak4_panel_bg_presentation_config(NSDictionary *config, BOOL fullscreen)
{
	if ([config[@"integrated"] boolValue] &&
	    [config[@"floating"] boolValue]) {
		NSMutableDictionary *resolved = [config mutableCopy];
		resolved[@"floatingness"] = @(fullscreen ? 0.0 : bg_floatingness);
		return resolved;
	}
	return config;
}

struct mak4_surface
mak4_panel_bg_surface(NSDictionary *config, NSScreen *screen, BOOL fullscreen)
{
	NSDictionary *resolved = mak4_panel_bg_presentation_config(config,
	    fullscreen);
	return mak4_surface_layout(resolved, screen.frame,
	    mak4_panel_bg_fixed_margins(config, NULL));
}

static CGImageRef
render_panel_image(NSString *dir, NSDictionary *config,
    const struct mak4_surface *s, CGFloat scale, char *errbuf, size_t err_cap)
{
	if (!dir)
		return NULL;
	return mak4_panel_image(dir.UTF8String, mak4_panel_bg_location(config),
	    s->borders, NSWidth(s->frame), NSHeight(s->frame), scale, errbuf,
	    err_cap);
}

NSString *
mak4_panel_bg_validate(NSDictionary *config)
{
	const char *err = mak4_surface_validate(config);
	NSString *assets, *opaqueDir, *marginErr = nil;

	if (err)
		return @(err);
	assets = assets_path(config);
	if (!assets)
		return nil;
	mak4_panel_bg_fixed_margins(config, &marginErr);
	if (marginErr.length)
		return [NSString stringWithFormat:@"ERROR: panel: %@\n",
		    marginErr];
	opaqueDir = opaque_assets_path(config);
	for (NSScreen *screen in NSScreen.screens) {
		BOOL fullscreen = mak4_native_fullscreen(
		    [screen.deviceDescription[@"NSScreenNumber"] unsignedIntValue]);
		struct mak4_surface s = mak4_panel_bg_surface(config, screen,
		    fullscreen);
		char errbuf[256] = "";
		CGImageRef rendered = render_panel_image(assets, config, &s,
		    screen.backingScaleFactor, errbuf, sizeof(errbuf));
		if (!rendered)
			return [NSString stringWithFormat:@"ERROR: panel: %s\n",
			    errbuf];
		CGImageRelease(rendered);
		if ([NSFileManager.defaultManager fileExistsAtPath:opaqueDir]) {
			CGImageRef opaque;
			errbuf[0] = '\0';
			opaque = render_panel_image(opaqueDir, config, &s,
			    screen.backingScaleFactor, errbuf, sizeof(errbuf));
			if (opaque)
				CGImageRelease(opaque);
			else if (errbuf[0])
				return [NSString stringWithFormat:
				    @"ERROR: opaque panel: %s\n", errbuf];
		}
	}
	return nil;
}

static void
animate_opacity(CALayer *layer, double target)
{
	double from;
	CABasicAnimation *animation;

	if (!layer)
		return;
	if (layer.opacity == (float)target)
		return;
	from = layer.presentationLayer ? layer.presentationLayer.opacity :
	    layer.opacity;
	[CATransaction begin];
	[CATransaction setDisableActions:YES];
	layer.opacity = (float)target;
	[CATransaction commit];
	if (fabs(from - target) < 1e-6) {
		[layer removeAnimationForKey:@"panelOpacity"];
		return;
	}
	animation = [CABasicAnimation animationWithKeyPath:@"opacity"];
	animation.fromValue = @(from);
	animation.toValue = @(target);
	animation.duration = MAK4_PANEL_LONG_DURATION / 1000.0;
	animation.timingFunction = [CAMediaTimingFunction
	    functionWithControlPoints:(float)mak4_panel_out_cubic[0]
	                             :(float)mak4_panel_out_cubic[1]
	                             :(float)mak4_panel_out_cubic[2]
	                             :(float)mak4_panel_out_cubic[3]];
	[layer addAnimation:animation forKey:@"panelOpacity"];
}

void
mak4_panel_bg_animate_opacity(CALayer *translucent, CALayer *opaque,
    double target, BOOL animate)
{
	BOOL changed;
	float visible;

	if (!translucent || !opaque)
		return;
	if (!animate) {
		[CATransaction begin];
		[CATransaction setDisableActions:YES];
		opaque.opacity = (float)target;
		translucent.opacity = (target == 1 && opaque.contents) ? 0 : 1;
		[opaque removeAnimationForKey:@"panelOpacity"];
		[translucent removeAnimationForKey:@"translucentVisibility"];
		[CATransaction commit];
		return;
	}
	changed = opaque.opacity != (float)target;
	animate_opacity(opaque, target);
	visible = (target == 1 && opaque.contents) ? 0 : 1;
	if (!changed && translucent.opacity == visible)
		return;
	[CATransaction begin];
	[CATransaction setDisableActions:YES];
	translucent.opacity = visible;
	[translucent removeAnimationForKey:@"translucentVisibility"];
	if (!visible && [opaque animationForKey:@"panelOpacity"]) {
		CAKeyframeAnimation *hold =
		    [CAKeyframeAnimation animationWithKeyPath:@"opacity"];
		hold.values = @[@1, @0];
		hold.keyTimes = @[@0, @1];
		hold.calculationMode = kCAAnimationDiscrete;
		hold.duration = MAK4_PANEL_LONG_DURATION / 1000.0;
		[translucent addAnimation:hold forKey:@"translucentVisibility"];
	}
	[CATransaction commit];
}

struct screen_spec {
	NSRect frame;
	double scale;
};

@implementation MAK4PanelBackground {
	NSMutableArray<NSPanel *> *_windows;
	NSMutableArray<NSValue *> *_regions;
	struct mak4_space_target *_targets;
	size_t _targetCount;
	size_t _targetCap;
	NSRect *_baseFrames;
	size_t _baseFrameCount;
	double *_poses;
	size_t _poseCount;
}

- (instancetype)init
{
	if ((self = [super init])) {
		_windows = [NSMutableArray new];
		_regions = [NSMutableArray new];
	}
	return self;
}

- (void)dealloc
{
	free(_targets);
	free(_baseFrames);
	free(_poses);
}

- (NSMutableArray<NSPanel *> *)windows { return _windows; }
- (NSMutableArray<NSValue *> *)regions { return _regions; }
- (size_t)targetCount { return _targetCount; }
- (const struct mak4_space_target *)spaceTargets { return _targets; }

- (void)addTarget:(const struct mak4_space_target *)target
{
	if (!target)
		return;
	if (_targetCount == _targetCap) {
		size_t next = _targetCap ? _targetCap * 2 : 4;
		struct mak4_space_target *grown = realloc(_targets,
		    next * sizeof(*_targets));
		if (!grown)
			return;
		_targets = grown;
		_targetCap = next;
	}
	_targets[_targetCount++] = *target;
}

- (NSRect)baseFrameAtIndex:(size_t)index
{
	return index < _baseFrameCount ? _baseFrames[index] : NSZeroRect;
}

- (void)setPoses:(const double *)poses count:(size_t)count
{
	free(_poses);
	_poses = NULL;
	_poseCount = 0;
	if (poses && count) {
		_poses = malloc(count * sizeof(*_poses));
		if (_poses) {
			memcpy(_poses, poses, count * sizeof(*_poses));
			_poseCount = count;
		}
	}
}

static void
render_endpoint(NSDictionary *config, struct mak4_panel_insets margins,
    struct screen_spec screen, double value, int kind)
{
	@autoreleasepool {
		NSMutableDictionary *pose = [config mutableCopy];
		struct mak4_surface s;
		char errbuf[256] = "";
		CGImageRef rendered = NULL;
		NSString *dir = assets_path(pose);
		const char *loc = mak4_panel_bg_location(pose);

		pose[@"integrated"] = @NO;
		pose[@"floatingness"] = @(value);
		s = mak4_surface_layout(pose, screen.frame, margins);
		if (kind == 0)
			rendered = render_panel_image(dir, pose, &s,
			    screen.scale, errbuf, sizeof(errbuf));
		else if (kind == 1)
			rendered = render_panel_image(opaque_assets_path(pose),
			    pose, &s, screen.scale, errbuf, sizeof(errbuf));
		else if (dir)
			rendered = mak4_panel_stretch_mask(dir.UTF8String, loc,
			    s.borders, NSWidth(s.frame), NSHeight(s.frame),
			    screen.scale, errbuf, sizeof(errbuf));
		mak4_panel_raster_use(NULL, rendered, s.geometry.frame.x,
		    MAK4_PANEL_FLOATING_GAP);
		if (rendered)
			CGImageRelease(rendered);
	}
}

+ (dispatch_group_t)prepareAsync:(NSDictionary *)config
{
	NSString *dir = assets_path(config);
	NSDictionary *snapshot;
	struct mak4_panel_insets margins;
	NSArray<NSScreen *> *screens;
	struct screen_spec *specs;
	size_t nscreens, total, i;
	dispatch_group_t group;
	dispatch_queue_t queue;

	if (!dir)
		return nil;
	snapshot = [config copy];
	margins = mak4_panel_bg_fixed_margins(snapshot, NULL);
	screens = NSScreen.screens;
	nscreens = screens.count;
	if (!nscreens)
		return nil;
	specs = calloc(nscreens, sizeof(*specs));
	if (!specs)
		return nil;
	for (i = 0; i < nscreens; i++) {
		specs[i].frame = screens[i].frame;
		specs[i].scale = screens[i].backingScaleFactor;
	}
	group = dispatch_group_create();
	queue = dispatch_get_global_queue(QOS_CLASS_DEFAULT, 0);
	total = nscreens * 6;
	for (i = 0; i < total; i++) {
		struct screen_spec spec = specs[i / 6];
		double value = ((i % 6) / 3) ? 1.0 : 0.0;
		int kind = (int)(i % 3);
		dispatch_group_async(group, queue, ^{
			render_endpoint(snapshot, margins, spec, value, kind);
		});
	}
	free(specs);
	return group;
}

- (void)prepare:(NSDictionary *)config
{
	dispatch_group_t group = [MAK4PanelBackground prepareAsync:config];
	if (group)
		dispatch_group_wait(group, DISPATCH_TIME_FOREVER);
}

- (NSView *)contentInPanel:(NSPanel *)panel
{
	for (NSView *view in panel.contentView.subviews)
		if ([view.identifier isEqual:@"mak4.panel-artwork"])
			return view;
	return nil;
}

static NSRect
local_rect(NSRect windowRect, NSRect frame, double x, double y, double w,
    double h)
{
	return NSMakeRect(NSMinX(windowRect) - NSMinX(frame) + x,
	    NSMaxY(windowRect) - NSMinY(frame) - y - h, w, h);
}

- (BOOL)updateWithConfig:(NSDictionary *)config
                 targets:(const struct mak4_space_target *)targets
                   count:(size_t)count
                   hosts:(NSArray<NSPanel *> *)hosts
        updateAppearance:(BOOL)updateAppearance
                   error:(NSString **)error
{
	NSArray *coverageSnapshot = updateAppearance ?
	    [MAK4PanelBackground coverage:config] : nil;
	NSColor *fallback;
	struct mak4_blur blur;
	BOOL shadows;
	NSString *assets;
	struct mak4_panel_shadow_assets tiles = {0};
	char errbuf[256] = "";
	BOOL haveShadow;
	double shared;
	struct mak4_raster_transition transition = {0};
	size_t i;

	NSCAssert(hosts.count == count,
	    @"Panel hosts must match their Space targets");
	_windows = [hosts mutableCopy];
	free(_targets);
	_targets = count ? malloc(count * sizeof(*_targets)) : NULL;
	_targetCap = count;
	_targetCount = (_targets && count) ? count : 0;
	if (_targets && count)
		memcpy(_targets, targets, count * sizeof(*_targets));

	free(_baseFrames);
	_baseFrames = count ? calloc(count, sizeof(*_baseFrames)) : NULL;
	_baseFrameCount = (_baseFrames && count) ? count : 0;

	[_regions removeAllObjects];

	fallback = mak4_panel_bg_color(config);
	blur = mak4_surface_blur(config);
	shadows = config[@"shadow"] ? [config[@"shadow"] boolValue] : YES;
	assets = assets_path(config);
	haveShadow = shadows && assets &&
	    mak4_panel_shadow(assets.UTF8String, &tiles, errbuf,
	    sizeof(errbuf));
	shared = bg_floatingness;

	for (i = 0; i < count; i++) {
		NSScreen *screen = targets[i].screen;
		struct mak4_surface s;
		struct mak4_panel_shadow shadow = {0};
		struct mak4_panel_insets p;
		NSRect frame, panelRect;
		NSPanel *panel;
		NSView *artwork;
		NSVisualEffectView *effect;
		NSArray<CALayer *> *layers;
		CALayer *frameLayer, *opaqueLayer;
		CGFloat scale;
		CGImageRef rendered, shape, opaque;
		double sigma;
		NSString *key;
		int t;

		if (i < _poseCount)
			bg_floatingness = _poses[i];
		s = mak4_panel_bg_surface(config, screen,
		    targets[i].fullscreen != 0);
		if (haveShadow) {
			struct mak4_panel_size sizes[8];
			struct mak4_panel_insets hints = {
			    tiles.hints[0], tiles.hints[1],
			    tiles.hints[2], tiles.hints[3]
			};
			for (t = 0; t < 8; t++) {
				sizes[t].w = tiles.sizes[t][0];
				sizes[t].h = tiles.sizes[t][1];
			}
			shadow = mak4_panel_shadow_layout(s.geometry, sizes,
			    hints);
		}
		p = shadow.padding;
		frame = NSMakeRect(NSMinX(s.window) - p.left,
		    NSMinY(s.window) - p.bottom,
		    NSWidth(s.window) + p.left + p.right,
		    NSHeight(s.window) + p.top + p.bottom);
		if ([config[@"floating"] boolValue] && !targets[i].fullscreen) {
			NSMutableDictionary *pose = [config mutableCopy];
			struct mak4_panel_insets margins =
			    mak4_panel_bg_fixed_margins(config, NULL);
			int gap;

			pose[@"integrated"] = @NO;
			for (gap = 0; gap <= MAK4_PANEL_FLOATING_GAP; gap++) {
				struct mak4_surface candidate;
				struct mak4_panel_insets padding = {0};
				NSRect extent;

				pose[@"floatingness"] =
				    @((double)gap / MAK4_PANEL_FLOATING_GAP);
				candidate = mak4_surface_layout(pose,
				    screen.frame, margins);
				if (haveShadow) {
					struct mak4_panel_size sizes[8];
					struct mak4_panel_insets hints = {
					    tiles.hints[0], tiles.hints[1],
					    tiles.hints[2], tiles.hints[3]
					};
					for (t = 0; t < 8; t++) {
						sizes[t].w = tiles.sizes[t][0];
						sizes[t].h = tiles.sizes[t][1];
					}
					padding = mak4_panel_shadow_layout(
					    candidate.geometry, sizes,
					    hints).padding;
				}
				extent = NSMakeRect(
				    NSMinX(candidate.window) - padding.left,
				    NSMinY(candidate.window) - padding.bottom,
				    NSWidth(candidate.window) + padding.left +
				    padding.right,
				    NSHeight(candidate.window) + padding.top +
				    padding.bottom);
				frame = NSUnionRect(frame, extent);
			}
		}
		if (_baseFrames)
			_baseFrames[i] = frame;
		panel = _windows[i];
		if (![self contentInPanel:panel]) {
			NSView *view = [[NSView alloc] initWithFrame:
			    NSMakeRect(0, 0, NSWidth(frame), NSHeight(frame))];
			NSVisualEffectView *fx = [[NSVisualEffectView alloc]
			    initWithFrame:NSZeroRect];
			NSView *overlay;
			NSMutableArray *sublayers = [NSMutableArray new];

			view.identifier = @"mak4.panel-artwork";
			view.autoresizingMask =
			    NSViewWidthSizable | NSViewHeightSizable;
			if (!mak4_panel_material_install(fx)) {
				bg_floatingness = shared;
				mak4_panel_shadow_release(&tiles);
				if (error)
					*error = @"Unsupported panel material "
					    "contract";
				return NO;
			}
			fx.blendingMode = NSVisualEffectBlendingModeBehindWindow;
			fx.state = NSVisualEffectStateActive;
			fx.hidden = YES;
			overlay = [[NSView alloc] initWithFrame:view.bounds];
			overlay.wantsLayer = YES;
			overlay.autoresizingMask =
			    NSViewWidthSizable | NSViewHeightSizable;
			for (t = 0; t < MAK4_PANEL_BG_SHADOW_LAYERS + 2; t++) {
				CALayer *layer = [CALayer layer];
				if (t == MAK4_PANEL_BG_SHADOW_LAYERS + 1)
					layer.opacity = 0;
				[sublayers addObject:layer];
			}
			overlay.layer.sublayers = sublayers;
			[view addSubview:fx];
			[view addSubview:overlay];
			[panel.contentView addSubview:view
			    positioned:NSWindowBelow relativeTo:nil];
		}
		if (!mak4_space_bind(panel, &targets[i])) {
			bg_floatingness = shared;
			mak4_panel_shadow_release(&tiles);
			if (error)
				*error = @"Native menu-Space assignment "
				    "unavailable";
			return NO;
		}
		if (!NSEqualRects(panel.frame, frame))
			[panel setFrame:frame display:NO];
		artwork = [self contentInPanel:panel];
		artwork.frame = panel.contentView.bounds;
		effect = (NSVisualEffectView *)artwork.subviews.firstObject;
		layers = artwork.subviews.lastObject.layer.sublayers;
		frameLayer = layers[MAK4_PANEL_BG_SHADOW_LAYERS];
		opaqueLayer = layers[MAK4_PANEL_BG_SHADOW_LAYERS + 1];
		panelRect = local_rect(s.window, frame, s.geometry.frame.x,
		    s.geometry.frame.y, s.geometry.frame.w, s.geometry.frame.h);
		[_regions addObject:[NSValue valueWithRect:NSRectFromCGRect(
		    mak4_coverage_region(NSRectToCGRect(s.window),
		    NSRectToCGRect(screen.frame),
		    mak4_panel_bg_location(config), 1))]];

		scale = screen.backingScaleFactor;
		errbuf[0] = '\0';
		rendered = render_panel_image(assets, config, &s, scale,
		    errbuf, sizeof(errbuf));
		if (assets && !rendered) {
			bg_floatingness = shared;
			mak4_panel_shadow_release(&tiles);
			if (error)
				*error = [NSString stringWithFormat:
				    @"Cannot render panel artwork: %s", errbuf];
			return NO;
		}
		mak4_panel_raster_use(&transition, rendered,
		    s.geometry.frame.x, MAK4_PANEL_FLOATING_GAP);

		[CATransaction begin];
		[CATransaction setDisableActions:YES];
		if (assets) {
			int sclamp = blur.strength < 0 ? 0 :
			    blur.strength > 15 ? 15 : blur.strength;
			sigma = mak4_panel_blur_sigma(sclamp);
		} else {
			sigma = 0;
		}
		if (sigma) {
			const char *loc = mak4_panel_bg_location(config);
			errbuf[0] = '\0';
			if (mak4_panel_mask_scale_matches(panel, scale))
				shape = mak4_panel_stretch_mask(
				    assets.UTF8String, loc, s.borders,
				    NSWidth(s.frame), NSHeight(s.frame), scale,
				    errbuf, sizeof(errbuf));
			else
				shape = mak4_panel_mask(assets.UTF8String, loc,
				    s.borders, NSWidth(s.frame),
				    NSHeight(s.frame), scale, errbuf,
				    sizeof(errbuf));
			if (!shape) {
				if (rendered)
					CGImageRelease(rendered);
				[CATransaction commit];
				bg_floatingness = shared;
				mak4_panel_shadow_release(&tiles);
				if (error)
					*error = [NSString stringWithFormat:
					    @"Cannot render panel blur mask: "
					    "%s", errbuf];
				return NO;
			}
		} else {
			shape = NULL;
		}
		mak4_panel_raster_use(&transition, shape, s.geometry.frame.x,
		    MAK4_PANEL_FLOATING_GAP);
		key = [NSString stringWithFormat:@"%g/%d/%d/%p/%@", sigma,
		    blur.saturation, blur.noise, shape,
		    NSStringFromRect(panelRect)];
		if (![effect.identifier isEqual:key]) {
			effect.identifier = key;
			effect.hidden = !shape;
			effect.frame = panelRect;
			if (!mak4_panel_material_configure(effect,
			    blur.strength, blur.saturation, shape,
			    NSSizeToCGSize(panelRect.size), scale)) {
				if (shape)
					CGImageRelease(shape);
				if (rendered)
					CGImageRelease(rendered);
				[CATransaction commit];
				bg_floatingness = shared;
				mak4_panel_shadow_release(&tiles);
				if (error)
					*error = @"Cannot configure panel "
					    "material";
				return NO;
			}
		}
		if (shape)
			CGImageRelease(shape);
		for (t = 0; t < MAK4_PANEL_BG_SHADOW_LAYERS; t++) {
			CALayer *tile = layers[t];
			struct mak4_panel_shadow_tile st = shadow.tiles[t];
			double tw, th;

			if (!haveShadow || !(st.dest.w > 0 && st.dest.h > 0)) {
				tile.contents = nil;
				tile.hidden = YES;
				continue;
			}
			tile.hidden = NO;
			tile.frame = local_rect(s.window, frame, st.dest.x,
			    st.dest.y, st.dest.w, st.dest.h);
			tile.contents = (__bridge id)tiles.tiles[t];
			tw = tiles.sizes[t][0];
			th = tiles.sizes[t][1];
			tile.contentsRect = CGRectMake(st.crop.x / tw,
			    1.0 - (st.crop.y + st.crop.h) / th,
			    st.crop.w / tw, st.crop.h / th);
			tile.contentsGravity = kCAGravityResize;
			tile.contentsScale = scale;
		}
		if (!NSEqualRects(frameLayer.frame, panelRect))
			frameLayer.frame = panelRect;
		if (rendered) {
			if ((__bridge id)rendered != frameLayer.contents)
				frameLayer.contents = (__bridge id)rendered;
			frameLayer.contentsScale = scale;
			frameLayer.backgroundColor = nil;
			CGImageRelease(rendered);
		} else {
			frameLayer.contents = nil;
			frameLayer.backgroundColor = fallback.CGColor;
		}
		if (!NSEqualRects(opaqueLayer.frame, panelRect))
			opaqueLayer.frame = panelRect;
		opaqueLayer.contentsScale = scale;
		opaqueLayer.hidden = NO;
		errbuf[0] = '\0';
		opaque = render_panel_image(opaque_assets_path(config), config,
		    &s, scale, errbuf, sizeof(errbuf));
		mak4_panel_raster_use(&transition, opaque, s.geometry.frame.x,
		    MAK4_PANEL_FLOATING_GAP);
		if (opaque) {
			if ((__bridge id)opaque != opaqueLayer.contents)
				opaqueLayer.contents = (__bridge id)opaque;
			CGImageRelease(opaque);
		} else {
			opaqueLayer.contents = nil;
		}
		[CATransaction commit];
	}
	bg_floatingness = shared;
	mak4_panel_shadow_release(&tiles);
	mak4_panel_raster_settle(&transition);
	if (updateAppearance)
		[self applyAppearance:config coverage:coverageSnapshot
		    indices:nil covered:nil animate:YES];
	return YES;
}

+ (NSArray *)coverage:(NSDictionary *)config
{
	return CFBridgingRelease(
	    mak4_background_coverage((__bridge CFDictionaryRef)config));
}

- (void)applyAppearance:(NSDictionary *)config
{
	[self applyAppearance:config
	             coverage:[MAK4PanelBackground coverage:config]
	              indices:nil covered:nil animate:YES];
}

- (void)applyAppearance:(NSDictionary *)config
               coverage:(NSArray *)coverage
                indices:(NSIndexSet *)indices
                covered:(BOOL (^)(NSRect, uint64_t))covered
                animate:(BOOL)animate
{
	struct mak4_panel_appearance appearance = {
	    MAK4_PANEL_ADAPTIVE, 0, 0, 1, 0
	};
	id mode;
	NSString *assets;
	BOOL pinned, pinnedCovered;
	double reference;
	NSArray<NSScreen *> *screens;
	NSUInteger i;

	if (!config || _windows.count != _regions.count)
		return;
	mode = config[@"opacityMode"];
	assets = assets_path(config);
	appearance.mode = mak4_panel_opacity_mode(
	    [mode isKindOfClass:NSString.class] ? [mode UTF8String] : NULL,
	    mak4_panel_theme_read(assets.fileSystemRepresentation)
	    .adaptiveTransparency);
	pinned = config[@"panelCovered"] != nil;
	pinnedCovered = [config[@"panelCovered"] boolValue];
	reference = mak4_coverage_primary_height();
	screens = NSScreen.screens;
	for (i = 0; i < _windows.count; i++) {
		NSDictionary *resolved;
		uint64_t space;
		NSArray<CALayer *> *layers;

		if (indices && ![indices containsIndex:i])
			continue;
		resolved = i < _targetCount ?
		    mak4_panel_bg_presentation_config(config,
		    _targets[i].fullscreen != 0) :
		    i < screens.count ?
		    mak4_panel_bg_presentation_config(config,
		    mak4_native_fullscreen([screens[i]
		    .deviceDescription[@"NSScreenNumber"] unsignedIntValue])) :
		    config;
		appearance.floating = [resolved[@"floating"] boolValue];
		space = i < _targetCount ? _targets[i].space : 0;
		if (pinned)
			appearance.screenCovered = pinnedCovered;
		else if (covered)
			appearance.screenCovered =
			    covered(_regions[i].rectValue, space);
		else
			appearance.screenCovered = mak4_windows_cover(
			    (__bridge CFArrayRef)coverage,
			    NSRectToCGRect(_regions[i].rectValue), reference);
		layers = [self contentInPanel:_windows[i]]
		    .subviews.lastObject.layer.sublayers;
		mak4_panel_bg_animate_opacity(
		    layers[MAK4_PANEL_BG_SHADOW_LAYERS],
		    layers[MAK4_PANEL_BG_SHADOW_LAYERS + 1],
		    mak4_panel_appearance_resolve(appearance).opaque ? 1.0 : 0.0,
		    animate);
	}
}

- (void)clear
{
	for (NSPanel *panel in _windows)
		[[self contentInPanel:panel] removeFromSuperview];
	[_windows removeAllObjects];
	[_regions removeAllObjects];
	_targetCount = 0;
	_baseFrameCount = 0;
}

- (double)panelOpacity
{
	CALayer *opaque;

	if (!_windows.count || _windows.count != _regions.count)
		return 0;
	opaque = [self contentInPanel:_windows[0]]
	    .subviews.lastObject.layer
	    .sublayers[MAK4_PANEL_BG_SHADOW_LAYERS + 1];
	return opaque.opacity;
}
@end
