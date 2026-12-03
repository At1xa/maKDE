/* Plasma artwork inside the panel host's windows, below its applets. */
#import "panel-background.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "../dock/frame.h"
#include "panel-appearance.h"
#include "panel-blur.h"
#include "panel-image.h"
#include "panel-material.h"
#include "panel-theme.h"
#include "window-coverage.h"

static BOOL bg_docked = NO;
static double bg_floatingness = 1.0;

BOOL mak4_panel_bg_docked(void) { return bg_docked; }
void mak4_panel_bg_set_docked(BOOL docked) { bg_docked = docked; }
double mak4_panel_bg_floatingness(void) { return bg_floatingness; }
void mak4_panel_bg_set_floatingness(double floatingness) { bg_floatingness = floatingness; }

static NSString *assets_path(NSDictionary *c) { id v = c[@"panelAssets"]; return [v isKindOfClass:NSString.class] ? v : nil; }
static NSString *opaque_assets_path(NSDictionary *c) { NSString *p = assets_path(c); return p ? [p stringByAppendingPathComponent:@"solid"] : nil; }
const char *mak4_panel_bg_location(NSDictionary *c) { return [c[@"location"] isEqual:@"bottom"] ? "bottom" : "top"; }

NSColor *mak4_panel_bg_color(NSDictionary *config) {
	return mak4_surface_color(config[@"background"], [NSColor colorWithSRGBRed:0.16 green:0.18 blue:0.20 alpha:1]);
}

struct mak4_panel_insets
mak4_panel_bg_fixed_margins(NSDictionary *config, NSString **error)
{
	NSString *path = assets_path(config);
	double m[4] = {0};
	char errbuf[256] = "";

	if (path && !mak4_panel_margins_err(path.UTF8String, mak4_panel_bg_location(config), m, errbuf, sizeof(errbuf))) {
		if (error) *error = @(errbuf);
		return (struct mak4_panel_insets){0};
	}
	return (struct mak4_panel_insets){(int)lround(m[0]), (int)lround(m[1]), (int)lround(m[2]), (int)lround(m[3])};
}

NSDictionary *
mak4_panel_bg_presentation_config(NSDictionary *config, BOOL fullscreen)
{
	if (![config[@"integrated"] boolValue] || ![config[@"floating"] boolValue])
		return config;
	NSMutableDictionary *resolved = [config mutableCopy];
	resolved[@"floatingness"] = @(fullscreen ? 0.0 : bg_floatingness);
	return resolved;
}

struct mak4_surface mak4_panel_bg_surface(NSDictionary *config, NSScreen *screen, BOOL fullscreen) {
	return mak4_surface_layout(mak4_panel_bg_presentation_config(config, fullscreen),
	    screen.frame, mak4_panel_bg_fixed_margins(config, NULL));
}

NSRect
mak4_panel_bg_coverage_region(NSDictionary *config, NSScreen *screen, BOOL fullscreen)
{
	struct mak4_surface s;

	if (!screen) return NSZeroRect;
	if ([config[@"integrated"] boolValue] && [config[@"floating"] boolValue] && !fullscreen) {
		NSMutableDictionary *f = [config mutableCopy];
		f[@"integrated"] = @NO; f[@"floatingness"] = @1.0;
		s = mak4_surface_layout(f, screen.frame, mak4_panel_bg_fixed_margins(config, NULL));
	} else
		s = mak4_panel_bg_surface(config, screen, fullscreen);
	return NSRectFromCGRect(mak4_coverage_region(NSRectToCGRect(s.window),
	    NSRectToCGRect(screen.frame), mak4_panel_bg_location(config), 1));
}

static BOOL
validate_slot_layout(struct mak4_panel_assets *assets, const struct mak4_surface *s,
    char *errbuf, size_t errcap)
{
	struct mak4_frame_piece_rect parts[MAK4_FRAME_PARTS];

	return mak4_frame_assets_layout(mak4_panel_assets_frame(assets),
	    mak4_panel_assets_side(assets), NSWidth(s->frame), NSHeight(s->frame),
	    s->borders, parts, NULL, NULL, errbuf, errcap) != 0;
}

static NSString *
validate_assets_layout(NSString *dir, const char *location,
    const struct mak4_surface *s, CGFloat scale, const char *kind)
{
	char errbuf[256] = "";
	struct mak4_panel_assets *assets;
	BOOL ok;

	if (scale != 1.0 && scale != 2.0)
		return [NSString stringWithFormat:@"ERROR: %s: Invalid panel geometry\n", kind];
	assets = mak4_panel_assets_retain(dir.UTF8String, location, errbuf, sizeof(errbuf));
	if (!assets)
		return [NSString stringWithFormat:@"ERROR: %s: %s\n", kind, errbuf];
	ok = validate_slot_layout(assets, s, errbuf, sizeof(errbuf));
	mak4_panel_assets_release(assets);
	return ok ? nil : [NSString stringWithFormat:@"ERROR: %s: %s\n", kind, errbuf];
}

static void noanim(void (^block)(void)) {
	[CATransaction begin];
	[CATransaction setDisableActions:YES];
	block();
	[CATransaction commit];
}

NSString *
mak4_panel_bg_validate(NSDictionary *config)
{
	const char *err = mak4_surface_validate(config), *loc;
	NSString *assets, *opaqueDir, *marginErr = nil, *msg;

	if (err)
		return @(err);
	if (!(assets = assets_path(config)))
		return nil;
	mak4_panel_bg_fixed_margins(config, &marginErr);
	if (marginErr.length)
		return [NSString stringWithFormat:@"ERROR: panel: %@\n", marginErr];
	loc = mak4_panel_bg_location(config);
	opaqueDir = opaque_assets_path(config);
	for (NSScreen *screen in NSScreen.screens) {
		BOOL fullscreen = mak4_native_fullscreen(
		    [screen.deviceDescription[@"NSScreenNumber"] unsignedIntValue]);
		struct mak4_surface s = mak4_panel_bg_surface(config, screen, fullscreen);
		if ((msg = validate_assets_layout(assets, loc, &s, screen.backingScaleFactor, "panel")))
			return msg;
		if ([NSFileManager.defaultManager fileExistsAtPath:opaqueDir] &&
		    (msg = validate_assets_layout(opaqueDir, loc, &s, screen.backingScaleFactor, "opaque panel")))
			return msg;
	}
	return nil;
}

static void
animate_opacity(CALayer *layer, double target)
{
	double from;
	CABasicAnimation *animation;

	if (!layer || layer.opacity == (float)target) return;
	from = layer.presentationLayer ? layer.presentationLayer.opacity : layer.opacity;
	noanim(^{ layer.opacity = (float)target; });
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
	    :(float)mak4_panel_out_cubic[1] :(float)mak4_panel_out_cubic[2]
	    :(float)mak4_panel_out_cubic[3]];
	[layer addAnimation:animation forKey:@"panelOpacity"];
}

void
mak4_panel_bg_animate_opacity(CALayer *translucent, CALayer *opaque, double target, BOOL animate)
{
	BOOL changed, hasOpaque;
	float visible;

	if (!translucent || !opaque) return;
	hasOpaque = opaque.contents != nil || opaque.sublayers.count > 0;
	visible = (target == 1 && hasOpaque) ? 0 : 1;
	if (!animate) {
		noanim(^{
			opaque.opacity = (float)target;
			translucent.opacity = visible;
			[opaque removeAnimationForKey:@"panelOpacity"];
			[translucent removeAnimationForKey:@"translucentVisibility"];
		});
		return;
	}
	changed = opaque.opacity != (float)target;
	animate_opacity(opaque, target);
	if (!changed && translucent.opacity == visible) return;
	noanim(^{
		translucent.opacity = visible;
		[translucent removeAnimationForKey:@"translucentVisibility"];
		if (!visible && [opaque animationForKey:@"panelOpacity"]) {
			CAKeyframeAnimation *hold = [CAKeyframeAnimation animationWithKeyPath:@"opacity"];
			hold.values = @[@1, @0];
			hold.keyTimes = @[@0, @1];
			hold.calculationMode = kCAAnimationDiscrete;
			hold.duration = MAK4_PANEL_LONG_DURATION / 1000.0;
			[translucent addAnimation:hold forKey:@"translucentVisibility"];
		}
	});
}

struct panel_bg_slot {
	struct mak4_panel_config config;
	struct mak4_panel_insets fixed;
	CGRect screenFrame;
	NSRect baseFrame;
	NSRect currentPanelRect;
	CGFloat scale;
	BOOL floating;
	BOOL fullscreen;
	int strength;
	int saturation;
	double pose;
	int endpointKind;
	struct mak4_panel_assets *frameAssets;
	struct mak4_panel_assets *opaqueAssets;
	CGImageRef dockedMask, floatingMask;
};

static void
release_slot(struct panel_bg_slot *s)
{
	if (!s) return;
	mak4_panel_assets_release(s->frameAssets);
	mak4_panel_assets_release(s->opaqueAssets);
	if (s->dockedMask) CGImageRelease(s->dockedMask);
	if (s->floatingMask) CGImageRelease(s->floatingMask);
	memset(s, 0, sizeof(*s));
	s->endpointKind = -1;
}

@implementation MAK4PanelBackground {
	NSMutableArray<NSPanel *> *_windows;
	NSMutableArray<NSValue *> *_regions;
	struct mak4_space_target *_targets;
	size_t _targetCount, _targetCap;
	NSRect *_baseFrames;
	size_t _baseFrameCount;
	double *_poses;
	size_t _poseCount;
	struct panel_bg_slot *_slots;
	size_t _slotCount;
	struct mak4_panel_shadow_assets _shadowTiles;
	BOOL _haveShadow;
	CGColorRef _fallbackColor;
}

- (instancetype)init {
	if ((self = [super init])) { _windows = [NSMutableArray new]; _regions = [NSMutableArray new]; }
	return self;
}
- (void)releaseSlots {
	for (size_t i = 0; i < _slotCount; i++) release_slot(&_slots[i]);
	free(_slots);
	_slots = NULL;
	_slotCount = 0;
}
- (void)dealloc {
	[self releaseSlots];
	mak4_panel_shadow_release(&_shadowTiles);
	if (_fallbackColor) { CGColorRelease(_fallbackColor); _fallbackColor = NULL; }
	free(_targets); free(_baseFrames); free(_poses);
}
- (NSMutableArray<NSPanel *> *)windows { return _windows; }
- (NSMutableArray<NSValue *> *)regions { return _regions; }
- (size_t)targetCount { return _targetCount; }
- (const struct mak4_space_target *)spaceTargets { return _targets; }
- (NSRect)baseFrameAtIndex:(size_t)index { return index < _baseFrameCount ? _baseFrames[index] : NSZeroRect; }
- (NSRect)panelFrameAtIndex:(size_t)index { return index < _slotCount ? _slots[index].currentPanelRect : NSZeroRect; }

- (void)addTarget:(const struct mak4_space_target *)target {
	if (!target) return;
	if (_targetCount == _targetCap) {
		size_t next = _targetCap ? _targetCap * 2 : 4;
		struct mak4_space_target *grown = realloc(_targets, next * sizeof(*_targets));
		if (!grown) return;
		_targets = grown; _targetCap = next;
	}
	_targets[_targetCount++] = *target;
}

- (void)setPoses:(const double *)poses count:(size_t)count {
	free(_poses); _poses = NULL; _poseCount = 0;
	if (poses && count && (_poses = malloc(count * sizeof(*_poses)))) {
		memcpy(_poses, poses, count * sizeof(*_poses));
		_poseCount = count;
	}
}

- (NSView *)contentInPanel:(NSPanel *)panel {
	for (NSView *view in panel.contentView.subviews)
		if ([view.identifier isEqual:@"mak4.panel-artwork"]) return view;
	return nil;
}

static NSDictionary *
noLayerActions(void)
{
	static NSDictionary *actions;
	id nullAction;

	if (!actions) {
		nullAction = NSNull.null;
		actions = @{
			@"contents": nullAction,
			@"contentsScale": nullAction,
			@"contentsRect": nullAction,
			@"contentsCenter": nullAction,
			@"frame": nullAction,
			@"bounds": nullAction,
			@"position": nullAction,
			@"hidden": nullAction,
			@"backgroundColor": nullAction,
			@"sublayers": nullAction,
			@"mask": nullAction,
			@"masksToBounds": nullAction,
			@"instanceCount": nullAction,
			@"instanceTransform": nullAction,
		};
	}
	return actions;
}

static NSRect local_rect(NSRect w, NSRect f, double x, double y, double rw, double rh) {
	return NSMakeRect(NSMinX(w) - NSMinX(f) + x, NSMaxY(w) - NSMinY(f) - y - rh, rw, rh);
}

static NSRect
shadow_frame(struct mak4_surface s, BOOL haveShadow,
    const struct mak4_panel_shadow_assets *tiles, struct mak4_panel_shadow *out)
{
	struct mak4_panel_shadow shadow = {0};
	struct mak4_panel_insets p;

	if (haveShadow) {
		struct mak4_panel_size sizes[8];
		struct mak4_panel_insets hints = {tiles->hints[0], tiles->hints[1], tiles->hints[2], tiles->hints[3]};
		for (int t = 0; t < 8; t++)
			sizes[t] = (struct mak4_panel_size){tiles->sizes[t][0], tiles->sizes[t][1]};
		shadow = mak4_panel_shadow_layout(s.geometry, sizes, hints);
	}
	if (out)
		*out = shadow;
	p = shadow.padding;
	return NSMakeRect(NSMinX(s.window) - p.left, NSMinY(s.window) - p.bottom,
	    NSWidth(s.window) + p.left + p.right, NSHeight(s.window) + p.top + p.bottom);
}

static NSView *
ensure_artwork(NSPanel *panel, NSRect frame)
{
	NSView *view = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, NSWidth(frame), NSHeight(frame))];
	NSVisualEffectView *fx = [[NSVisualEffectView alloc] initWithFrame:NSZeroRect];
	NSView *overlay = [[NSView alloc] initWithFrame:view.bounds];
	NSMutableArray *sublayers = [NSMutableArray new];

	if (!mak4_panel_material_install(fx))
		return nil;
	fx.wantsLayer = YES;
	view.identifier = @"mak4.panel-artwork";
	view.autoresizingMask = overlay.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
	fx.blendingMode = NSVisualEffectBlendingModeBehindWindow;
	fx.state = NSVisualEffectStateActive;
	overlay.wantsLayer = YES;
	for (int t = 0; t < MAK4_PANEL_BG_SHADOW_LAYERS + 2; t++) {
		CALayer *layer = [CALayer layer];
		if (t < MAK4_PANEL_BG_SHADOW_LAYERS)
			layer.actions = noLayerActions();
		else if (t == MAK4_PANEL_BG_SHADOW_LAYERS + 1)
			layer.opacity = 0;
		[sublayers addObject:layer];
	}
	overlay.layer.sublayers = sublayers;
	[view addSubview:fx];
	[view addSubview:overlay];
	[panel.contentView addSubview:view positioned:NSWindowBelow relativeTo:nil];
	return view;
}

static NSArray<CALayer *> *
ensure_piece_sublayers(CALayer *parent)
{
	NSMutableArray<CALayer *> *subs;

	if (parent.sublayers.count == MAK4_FRAME_PARTS)
		return parent.sublayers;
	subs = [NSMutableArray arrayWithCapacity:MAK4_FRAME_PARTS];
	for (int i = 0; i < MAK4_FRAME_PARTS; i++) {
		CALayer *sub = [CALayer layer];
		sub.actions = noLayerActions();
		sub.contentsGravity = kCAGravityResize;
		sub.edgeAntialiasingMask = 0;
		[subs addObject:sub];
	}
	parent.sublayers = subs;
	return subs;
}

static void
clear_piece_layer(CALayer *layer, BOOL contents, BOOL bg, BOOL subs)
{
	if (contents && layer.contents) layer.contents = nil;
	if (bg && layer.backgroundColor) layer.backgroundColor = nil;
	if (subs && layer.sublayers.count) layer.sublayers = nil;
	if (subs && layer.masksToBounds) layer.masksToBounds = NO;
}

static void
configure_piece_layer(CALayer *layer, const struct mak4_frame_piece_rect *pr,
    double panelHeight, CGFloat scale, BOOL updateContents)
{
	const struct mak4_frame_piece *p = pr->piece;
	NSRect rect;

	if (!p || pr->w <= 0.0 || pr->h <= 0.0) {
		if (!layer.hidden)
			layer.hidden = YES;
		if (updateContents)
			clear_piece_layer(layer, YES, YES, YES);
		return;
	}
	rect = NSMakeRect(pr->x, panelHeight - pr->y - pr->h, pr->w, pr->h);
	if (layer.hidden)
		layer.hidden = NO;
	if (!NSEqualRects(layer.frame, rect))
		layer.frame = rect;
	if (p->solid) {
		if (updateContents || !layer.backgroundColor) {
			CGColorRef col = CGColorCreateSRGB(
			    p->rgba[0], p->rgba[1], p->rgba[2], p->rgba[3]);
			clear_piece_layer(layer, YES, NO, YES);
			layer.backgroundColor = col;
			CGColorRelease(col);
		}
		return;
	}
	if (p->tile && p->w > 0.0 && p->h > 0.0) {
		CAReplicatorLayer *rx, *ry;
		CALayer *tile;
		NSInteger nx = (NSInteger)ceil(pr->w / p->w);
		NSInteger ny = (NSInteger)ceil(pr->h / p->h);
		CGRect bounds = CGRectMake(0, 0, pr->w, pr->h);
		CGRect tileFrame = CGRectMake(0, pr->h - p->h, p->w, p->h);

		if (nx < 1) nx = 1;
		if (ny < 1) ny = 1;
		if (updateContents)
			clear_piece_layer(layer, YES, YES, NO);
		if (!layer.masksToBounds)
			layer.masksToBounds = YES;
		rx = (CAReplicatorLayer *)layer.sublayers.firstObject;
		if (![rx isKindOfClass:CAReplicatorLayer.class] ||
		    ![rx.sublayers.firstObject isKindOfClass:CAReplicatorLayer.class] ||
		    rx.sublayers.firstObject.sublayers.count != 1) {
			rx = [CAReplicatorLayer layer];
			ry = [CAReplicatorLayer layer];
			tile = [CALayer layer];
			rx.actions = noLayerActions();
			ry.actions = noLayerActions();
			tile.actions = noLayerActions();
			tile.contentsGravity = kCAGravityResize;
			tile.edgeAntialiasingMask = 0;
			[ry addSublayer:tile];
			[rx addSublayer:ry];
			layer.sublayers = @[rx];
		} else {
			ry = (CAReplicatorLayer *)rx.sublayers.firstObject;
			tile = ry.sublayers.firstObject;
		}
		if (!CGRectEqualToRect(rx.frame, bounds)) rx.frame = bounds;
		if (rx.instanceCount != nx) rx.instanceCount = nx;
		rx.instanceTransform = CATransform3DMakeTranslation(p->w, 0, 0);
		if (!CGRectEqualToRect(ry.frame, bounds)) ry.frame = bounds;
		if (ry.instanceCount != ny) ry.instanceCount = ny;
		ry.instanceTransform = CATransform3DMakeTranslation(0, -p->h, 0);
		if (!CGRectEqualToRect(tile.frame, tileFrame)) tile.frame = tileFrame;
		if ((__bridge id)p->image != tile.contents) tile.contents = (__bridge id)p->image;
		if (tile.contentsScale != scale) tile.contentsScale = scale;
		return;
	}
	if (updateContents || layer.contents != (__bridge id)p->image) {
		clear_piece_layer(layer, NO, YES, YES);
		if ((__bridge id)p->image != layer.contents)
			layer.contents = (__bridge id)p->image;
		if (layer.contentsScale != scale)
			layer.contentsScale = scale;
	}
}

static void
apply_nine_slice(CALayer *hostLayer, NSRect panelRect,
    struct mak4_panel_assets *assets, unsigned borders, CGFloat scale,
    BOOL withBg, CGColorRef fallbackColor, BOOL updateContents)
{
	const struct mak4_frame_assets *fa = mak4_panel_assets_frame(assets);
	const char *side = mak4_panel_assets_side(assets);
	struct mak4_frame_piece_rect parts[MAK4_FRAME_PARTS];
	struct mak4_frame_piece_rect maskParts[MAK4_FRAME_PARTS];
	int composed = 0;
	double w = NSWidth(panelRect), h = NSHeight(panelRect);
	NSArray<CALayer *> *subs;
	CALayer *centerLayer;

	if (!NSEqualRects(hostLayer.frame, panelRect))
		hostLayer.frame = panelRect;
	if (hostLayer.contentsScale != scale)
		hostLayer.contentsScale = scale;
	if (hostLayer.contents)
		hostLayer.contents = nil;
	if (!fa || !side || w <= 0.0 || h <= 0.0 ||
	    !mak4_frame_assets_layout(fa, side, w, h, borders, parts,
	        &composed, maskParts, NULL, 0)) {
		if (hostLayer.sublayers.count)
			hostLayer.sublayers = nil;
		if (withBg)
			hostLayer.backgroundColor = fallbackColor;
		else if (hostLayer.backgroundColor)
			hostLayer.backgroundColor = nil;
		return;
	}
	if (hostLayer.backgroundColor)
		hostLayer.backgroundColor = nil;
	subs = ensure_piece_sublayers(hostLayer);
	for (int i = 0; i < MAK4_FRAME_PARTS; i++)
		configure_piece_layer(subs[i], &parts[i], h, scale, updateContents);
	centerLayer = subs[MAK4_FRAME_CENTER];
	if (composed) {
		CALayer *maskRoot = centerLayer.mask;
		NSArray<CALayer *> *maskSubs;
		CGRect bounds = CGRectMake(0, 0, w, h);

		if (!maskRoot) {
			maskRoot = [CALayer layer];
			maskRoot.actions = noLayerActions();
			centerLayer.mask = maskRoot;
		}
		if (!CGRectEqualToRect(maskRoot.frame, bounds))
			maskRoot.frame = bounds;
		maskSubs = ensure_piece_sublayers(maskRoot);
		for (int i = 0; i < MAK4_FRAME_PARTS; i++)
			configure_piece_layer(maskSubs[i], &maskParts[i], h,
			    scale, updateContents);
	} else if (centerLayer.mask) {
		centerLayer.mask = nil;
	}
}

static void
apply_slot_pose(struct panel_bg_slot *slot, NSPanel *panel, double pose,
    const struct mak4_panel_shadow_assets *tiles, BOOL haveShadow,
    CGColorRef fallbackColor, BOOL force)
{
	struct mak4_panel_config cfg;
	struct mak4_panel_rect display;
	struct mak4_panel_continuous cg;
	struct mak4_panel_shadow shadow = {0};
	NSRect wRect, panelRect;
	NSView *artwork = nil;
	NSVisualEffectView *effect;
	NSArray<CALayer *> *layers;
	CALayer *frameLayer, *opaqueLayer;
	int wantKind;
	BOOL swapEndpoint;
	CGImageRef maskImg;

	if (!slot || !panel) return;
	for (NSView *view in panel.contentView.subviews)
		if ([view.identifier isEqual:@"mak4.panel-artwork"]) { artwork = view; break; }
	if (!artwork || artwork.subviews.count < 2) return;
	effect = (NSVisualEffectView *)artwork.subviews.firstObject;
	layers = artwork.subviews.lastObject.layer.sublayers;
	if (![effect isKindOfClass:NSVisualEffectView.class] ||
	    layers.count < MAK4_PANEL_BG_SHADOW_LAYERS + 2)
		return;
	frameLayer = layers[MAK4_PANEL_BG_SHADOW_LAYERS];
	opaqueLayer = layers[MAK4_PANEL_BG_SHADOW_LAYERS + 1];

	pose = pose < 0.0 ? 0.0 : pose > 1.0 ? 1.0 : pose;
	cfg = slot->config;
	if (slot->floating && !slot->fullscreen)
		cfg.floatingness = pose;
	display = (struct mak4_panel_rect){
	    (int)lround(CGRectGetMinX(slot->screenFrame)), 0,
	    (int)lround(slot->screenFrame.size.width),
	    (int)lround(slot->screenFrame.size.height)};
	cg = mak4_panel_layout_continuous(cfg, display, display.w, slot->fixed, 0);
	wRect = NSMakeRect(cg.window.x,
	    CGRectGetMaxY(slot->screenFrame) - cg.window.y - cg.window.h,
	    cg.window.w, cg.window.h);
	panelRect = local_rect(wRect, slot->baseFrame,
	    cg.frame.x, cg.frame.y, cg.frame.w, cg.frame.h);

	wantKind = (slot->floating && !slot->fullscreen && pose > 1e-6) ? 1 : 0;
	swapEndpoint = force || wantKind != slot->endpointKind;
	maskImg = wantKind ? slot->floatingMask : slot->dockedMask;

	if (!NSEqualRects(effect.frame, panelRect))
		effect.frame = panelRect;
	if (swapEndpoint) {
		effect.identifier = [NSString stringWithFormat:@"%d/%d/%d/%p",
		    slot->strength, slot->saturation, wantKind, maskImg];
		if (!mak4_panel_material_configure(effect, slot->strength,
		        slot->saturation, maskImg, NSSizeToCGSize(panelRect.size),
		        slot->scale))
			fprintf(stderr, "Panel: cannot configure panel material\n");
	} else {
		mak4_panel_material_resize(effect, NSSizeToCGSize(panelRect.size));
	}

	if (haveShadow && tiles) {
		struct mak4_panel_size sizes[8];
		struct mak4_panel_insets hints = {
		    tiles->hints[0], tiles->hints[1], tiles->hints[2], tiles->hints[3]};
		for (int t = 0; t < 8; t++)
			sizes[t] = (struct mak4_panel_size){tiles->sizes[t][0], tiles->sizes[t][1]};
		shadow = mak4_panel_shadow_layout_continuous(cg, sizes, hints);
	}
	for (int t = 0; t < MAK4_PANEL_BG_SHADOW_LAYERS; t++) {
		CALayer *tile = layers[t];
		struct mak4_panel_shadow_tile st = shadow.tiles[t];
		double tw, th;
		NSRect dest;
		CGRect crop;

		if (!haveShadow || !(st.dest.w > 0 && st.dest.h > 0)) {
			if (tile.contents) tile.contents = nil;
			if (!tile.hidden) tile.hidden = YES;
			continue;
		}
		tw = tiles->sizes[t][0];
		th = tiles->sizes[t][1];
		dest = local_rect(wRect, slot->baseFrame,
		    st.dest.x, st.dest.y, st.dest.w, st.dest.h);
		crop = CGRectMake(st.crop.x / tw, 1.0 - (st.crop.y + st.crop.h) / th,
		    st.crop.w / tw, st.crop.h / th);
		if (tile.hidden) tile.hidden = NO;
		if (!NSEqualRects(tile.frame, dest)) tile.frame = dest;
		if ((__bridge id)tiles->tiles[t] != tile.contents)
			tile.contents = (__bridge id)tiles->tiles[t];
		if (!CGRectEqualToRect(tile.contentsRect, crop))
			tile.contentsRect = crop;
		if (![tile.contentsGravity isEqual:kCAGravityResize])
			tile.contentsGravity = kCAGravityResize;
		if (tile.contentsScale != slot->scale)
			tile.contentsScale = slot->scale;
	}

	apply_nine_slice(frameLayer, panelRect, slot->frameAssets, cg.borders,
	    slot->scale, YES, fallbackColor, swapEndpoint);
	if (opaqueLayer.hidden)
		opaqueLayer.hidden = NO;
	apply_nine_slice(opaqueLayer, panelRect, slot->opaqueAssets, cg.borders,
	    slot->scale, NO, NULL, swapEndpoint);

	slot->pose = pose;
	slot->endpointKind = wantKind;
	slot->currentPanelRect = panelRect;
}

static CGImageRef
build_mask(NSPanel *panel, NSString *dir, const char *loc,
    const struct mak4_surface *s, CGFloat scale, NSString **errMsg)
{
	char errbuf[256] = "";
	CGImageRef (*fn)(const char *, const char *, unsigned, double, double,
	    double, char *, size_t) = panel.backingScaleFactor == scale ?
	    mak4_panel_stretch_mask : mak4_panel_mask;
	CGImageRef img = fn(dir.UTF8String, loc, s->borders,
	    NSWidth(s->frame), NSHeight(s->frame), scale, errbuf, sizeof(errbuf));

	if (!img && errMsg)
		*errMsg = [NSString stringWithFormat:@"Cannot render panel blur mask: %s", errbuf];
	return img;
}

- (BOOL)updateWithConfig:(NSDictionary *)config
                 targets:(const struct mak4_space_target *)targets
                   count:(size_t)count
                   hosts:(NSArray<NSPanel *> *)hosts
        updateAppearance:(BOOL)updateAppearance
                   error:(NSString **)error
{
	NSArray *coverageSnapshot = updateAppearance ? [MAK4PanelBackground coverage:config] : nil;
	NSColor *fallback = mak4_panel_bg_color(config);
	CGColorRef fallbackColor = CGColorRetain(fallback.CGColor);
	struct mak4_blur blur = mak4_surface_blur(config);
	BOOL shadows = config[@"shadow"] ? [config[@"shadow"] boolValue] : YES;
	NSString *assets = assets_path(config), *opaqueDir = opaque_assets_path(config), *errMsg = nil;
	struct mak4_panel_shadow_assets tiles = {0};
	char errbuf[256] = "";
	BOOL haveShadow = shadows && assets &&
	    mak4_panel_shadow(assets.UTF8String, &tiles, errbuf, sizeof(errbuf));
	double shared = bg_floatingness;
	struct mak4_panel_insets fixedMargins = mak4_panel_bg_fixed_margins(config, NULL);
	const char *loc = mak4_panel_bg_location(config);
	struct panel_bg_slot *newSlots;
	int strength = blur.strength < 1 ? 1 : blur.strength > 15 ? 15 : blur.strength;

	if (hosts.count != count || (count && !targets)) {
		fprintf(stderr, "Panel: background hosts (%lu) do not match Space targets (%zu)\n",
		    (unsigned long)hosts.count, count);
		CGColorRelease(fallbackColor);
		mak4_panel_shadow_release(&tiles);
		if (error) *error = @"Panel hosts do not match their Space targets";
		return NO;
	}
	newSlots = count ? calloc(count, sizeof(*newSlots)) : NULL;
	if (count && !newSlots) {
		CGColorRelease(fallbackColor);
		mak4_panel_shadow_release(&tiles);
		if (error) *error = @"Out of memory";
		return NO;
	}
	for (size_t i = 0; i < count; i++) newSlots[i].endpointKind = -1;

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

	for (size_t i = 0; i < count; i++) {
		NSScreen *screen = targets[i].screen;
		NSPanel *panel = _windows[i];
		struct mak4_surface s, dockedSurf, floatSurf;
		struct mak4_panel_shadow shadow = {0};
		NSRect frame;
		NSView *artwork;
		CGFloat scale;
		BOOL isFloatingDesktop, isAnimated;
		double pose;
		struct panel_bg_slot *slot = &newSlots[i];

		if (!screen || !panel) {
			errMsg = @"Missing screen or panel host window";
			goto fail;
		}
		scale = screen.backingScaleFactor > 0 ? screen.backingScaleFactor : 1.0;
		pose = i < _poseCount ? _poses[i] : shared;
		pose = pose < 0.0 ? 0.0 : pose > 1.0 ? 1.0 : pose;
		bg_floatingness = pose;

		isFloatingDesktop = [config[@"floating"] boolValue] && !targets[i].fullscreen;
		isAnimated = isFloatingDesktop && [config[@"integrated"] boolValue];
		s = mak4_panel_bg_surface(config, screen, targets[i].fullscreen != 0);
		frame = shadow_frame(s, haveShadow, &tiles, &shadow);
		if (isFloatingDesktop) {
			NSMutableDictionary *poseCfg = [config mutableCopy];
			poseCfg[@"integrated"] = @NO;
			for (int gap = 0; gap <= MAK4_PANEL_FLOATING_GAP; gap++) {
				poseCfg[@"floatingness"] = @((double)gap / MAK4_PANEL_FLOATING_GAP);
				frame = NSUnionRect(frame, shadow_frame(
				    mak4_surface_layout(poseCfg, screen.frame, fixedMargins),
				    haveShadow, &tiles, NULL));
			}
		}
		if (_baseFrames)
			_baseFrames[i] = frame;
		if (!(artwork = [self contentInPanel:panel]) && !(artwork = ensure_artwork(panel, frame))) {
			errMsg = @"Unsupported panel material contract";
			goto fail;
		}
		if (!mak4_space_bind(panel, &targets[i])) {
			errMsg = @"Native menu-Space assignment unavailable";
			goto fail;
		}
		if (!NSEqualRects(panel.frame, frame))
			[panel setFrame:frame display:NO];
		artwork.frame = panel.contentView.bounds;
		[_regions addObject:[NSValue valueWithRect:
		    mak4_panel_bg_coverage_region(config, screen, targets[i].fullscreen != 0)]];

		if (isAnimated) {
			NSMutableDictionary *ep = [config mutableCopy];
			ep[@"integrated"] = @NO;
			ep[@"floatingness"] = @0.0;
			dockedSurf = mak4_surface_layout(ep, screen.frame, fixedMargins);
			ep[@"floatingness"] = @1.0;
			floatSurf = mak4_surface_layout(ep, screen.frame, fixedMargins);
		} else {
			dockedSurf = s;
			floatSurf = s;
		}

		slot->config = mak4_surface_config(
		    mak4_panel_bg_presentation_config(config, targets[i].fullscreen != 0));
		slot->fixed = fixedMargins;
		slot->screenFrame = NSRectToCGRect(screen.frame);
		slot->baseFrame = frame;
		slot->scale = scale;
		slot->floating = isAnimated;
		slot->fullscreen = targets[i].fullscreen != 0;
		slot->strength = strength;
		slot->saturation = blur.saturation;
		slot->pose = pose;

		if (assets) {
			errbuf[0] = '\0';
			if (!(slot->frameAssets = mak4_panel_assets_retain(assets.UTF8String, loc, errbuf, sizeof(errbuf))) ||
			    !validate_slot_layout(slot->frameAssets, &dockedSurf, errbuf, sizeof(errbuf)) ||
			    (isAnimated && !validate_slot_layout(slot->frameAssets, &floatSurf, errbuf, sizeof(errbuf)))) {
				errMsg = [NSString stringWithFormat:@"Cannot render panel artwork: %s", errbuf];
				goto fail;
			}
			if (!(slot->dockedMask = build_mask(panel, assets, loc, &dockedSurf, scale, &errMsg)))
				goto fail;
			if (isAnimated && !(slot->floatingMask = build_mask(panel, assets, loc, &floatSurf, scale, &errMsg)))
				goto fail;
			if (opaqueDir && [NSFileManager.defaultManager fileExistsAtPath:opaqueDir]) {
				char oerr[256] = "";
				slot->opaqueAssets = mak4_panel_assets_retain(opaqueDir.UTF8String, loc, oerr, sizeof(oerr));
				if (slot->opaqueAssets &&
				    (!validate_slot_layout(slot->opaqueAssets, &dockedSurf, oerr, sizeof(oerr)) ||
				    (isAnimated && !validate_slot_layout(slot->opaqueAssets, &floatSurf, oerr, sizeof(oerr))))) {
					mak4_panel_assets_release(slot->opaqueAssets);
					slot->opaqueAssets = NULL;
				}
			}
		}

		[CATransaction begin];
		[CATransaction setDisableActions:YES];
		apply_slot_pose(slot, panel, pose, &tiles, haveShadow, fallbackColor, YES);
		[CATransaction commit];
		continue;
	fail:
		for (size_t j = 0; j < count; j++) release_slot(&newSlots[j]);
		free(newSlots);
		CGColorRelease(fallbackColor);
		bg_floatingness = shared;
		mak4_panel_shadow_release(&tiles);
		if (error)
			*error = errMsg;
		return NO;
	}

	[self releaseSlots];
	_slots = newSlots;
	_slotCount = count;
	mak4_panel_shadow_release(&_shadowTiles);
	_shadowTiles = tiles;
	_haveShadow = haveShadow;
	if (_fallbackColor) CGColorRelease(_fallbackColor);
	_fallbackColor = fallbackColor;
	bg_floatingness = shared;
	if (updateAppearance)
		[self applyAppearance:config coverage:coverageSnapshot indices:nil covered:nil animate:YES];
	return YES;
}

- (BOOL)updatePoses:(const double *)poses count:(size_t)count {
	BOOL began = NO;
	if (!poses || count != _slotCount || count != _windows.count) return NO;
	[self setPoses:poses count:count];
	for (size_t i = 0; i < count; i++) {
		double pose = poses[i] < 0.0 ? 0.0 : poses[i] > 1.0 ? 1.0 : poses[i];
		if (fabs(_slots[i].pose - pose) < 1e-6 && _slots[i].endpointKind >= 0) continue;
		if (!began) {
			[CATransaction begin];
			[CATransaction setDisableActions:YES];
			began = YES;
		}
		apply_slot_pose(&_slots[i], _windows[i], pose, &_shadowTiles,
		    _haveShadow, _fallbackColor, NO);
	}
	if (began) [CATransaction commit];
	return YES;
}

+ (NSArray *)coverage:(NSDictionary *)config {
	return CFBridgingRelease(mak4_background_coverage((__bridge CFDictionaryRef)config));
}

- (void)applyAppearance:(NSDictionary *)config {
	[self applyAppearance:config coverage:[MAK4PanelBackground coverage:config] indices:nil covered:nil animate:YES];
}

- (void)applyAppearance:(NSDictionary *)config
               coverage:(NSArray *)coverage
                indices:(NSIndexSet *)indices
                covered:(BOOL (^)(NSRect region, uint64_t space))covered
                animate:(BOOL)animate
{
	struct mak4_panel_appearance appearance = {MAK4_PANEL_ADAPTIVE, 0, 0, 1, 0};
	id mode;
	NSString *assets;
	BOOL pinned, pinnedCovered;
	double reference;
	NSArray<NSScreen *> *screens;

	if (!config || _windows.count != _regions.count)
		return;
	mode = config[@"opacityMode"];
	assets = assets_path(config);
	appearance.mode = mak4_panel_opacity_mode(
	    [mode isKindOfClass:NSString.class] ? [mode UTF8String] : NULL,
	    mak4_panel_theme_read(assets.fileSystemRepresentation).adaptiveTransparency);
	pinned = config[@"panelCovered"] != nil;
	pinnedCovered = [config[@"panelCovered"] boolValue];
	reference = mak4_coverage_primary_height();
	screens = NSScreen.screens;
	for (NSUInteger i = 0; i < _windows.count; i++) {
		if (indices && ![indices containsIndex:i])
			continue;
		NSDictionary *resolved = i < _targetCount ?
		    mak4_panel_bg_presentation_config(config, _targets[i].fullscreen != 0) :
		    i < screens.count ? mak4_panel_bg_presentation_config(config,
		    mak4_native_fullscreen([screens[i].deviceDescription[@"NSScreenNumber"] unsignedIntValue])) :
		    config;
		appearance.floating = [resolved[@"floating"] boolValue];
		uint64_t space = i < _targetCount ? _targets[i].space : 0;
		appearance.screenCovered = pinned ? pinnedCovered :
		    covered ? covered(_regions[i].rectValue, space) :
		    mak4_windows_cover((__bridge CFArrayRef)coverage, NSRectToCGRect(_regions[i].rectValue), reference);
		NSArray<CALayer *> *layers = [self contentInPanel:_windows[i]].subviews.lastObject.layer.sublayers;
		if (layers.count < MAK4_PANEL_BG_SHADOW_LAYERS + 2) continue;
		mak4_panel_bg_animate_opacity(layers[MAK4_PANEL_BG_SHADOW_LAYERS],
		    layers[MAK4_PANEL_BG_SHADOW_LAYERS + 1],
		    mak4_panel_appearance_resolve(appearance).opaque ? 1.0 : 0.0, animate);
	}
}

- (void)clear {
	[self releaseSlots];
	mak4_panel_shadow_release(&_shadowTiles);
	_haveShadow = NO;
	if (_fallbackColor) { CGColorRelease(_fallbackColor); _fallbackColor = NULL; }
	for (NSPanel *panel in _windows) [[self contentInPanel:panel] removeFromSuperview];
	[_windows removeAllObjects]; [_regions removeAllObjects];
	_targetCount = _baseFrameCount = 0;
}

- (double)panelOpacity {
	NSArray<CALayer *> *layers;
	if (!_windows.count || _windows.count != _regions.count) return 0;
	layers = [self contentInPanel:_windows[0]].subviews.lastObject.layer.sublayers;
	if (layers.count < MAK4_PANEL_BG_SHADOW_LAYERS + 2) return 0;
	return layers[MAK4_PANEL_BG_SHADOW_LAYERS + 1].opacity;
}
@end