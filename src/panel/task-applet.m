#import "task-applet.h"
#import <QuartzCore/QuartzCore.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#include <limits.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>

#include "../image.h"
#include "../menubar/popup-anchor.h"
#include "task-geometry.h"
#include "task-image.h"
#include "task-badge.h"
#include "badge-text.h"
#include "icon-highlight.h"
#include "presentation-cache.h"

static void
releaseImage(CGImageRef *image)
{
	if (*image) {
		CGImageRelease(*image);
		*image = NULL;
	}
}

static void
releaseContext(CGContextRef *context)
{
	if (*context) {
		CGContextRelease(*context);
		*context = NULL;
	}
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
			@"frame": nullAction,
			@"bounds": nullAction,
			@"position": nullAction,
			@"hidden": nullAction,
			@"opacity": nullAction,
		};
	}
	return actions;
}

static CALayer *
makeSublayer(CALayer *parent)
{
	CALayer *layer = [CALayer layer];

	layer.actions = noLayerActions();
	layer.contentsGravity = kCAGravityResize;
	[parent addSublayer:layer];
	return layer;
}

static void
ensureTaskMenuImagesVisible(NSMenu *menu)
{
	SEL sel;

	if (!menu)
		return;
	sel = @selector(setPreferredImageVisibility:);
	for (NSMenuItem *item in menu.itemArray) {
		if (item.image && [item respondsToSelector:sel])
			((void (*)(id, SEL, NSInteger))objc_msgSend)(item, sel, 1);
		if (item.hasSubmenu)
			ensureTaskMenuImagesVisible(item.submenu);
	}
}

static NSRect
taskIconContent(NSImage *image)
{
	static const char contentKey = 0;
	NSValue *cached;
	NSRect proposed, result;
	CGImageRef bitmap;
	double pw, ph, side, x, top, sx, sy;
	size_t width, height;
	unsigned char *pixels;
	CGRect b;

	if (!image || image.size.width <= 0 || image.size.height <= 0)
		return NSZeroRect;
	cached = objc_getAssociatedObject(image, &contentKey);
	if (cached)
		return cached.rectValue;
	proposed = NSMakeRect(0, 0, 256, 256);
	result = NSZeroRect;
	bitmap = [image CGImageForProposedRect:&proposed context:nil hints:nil];
	if (!bitmap)
		return NSZeroRect;
	pw = CGImageGetWidth(bitmap);
	ph = CGImageGetHeight(bitmap);
	pixels = mak4_image_pixels_limit(bitmap, &width, &height, 8192);
	if (!pixels)
		return NSZeroRect;
	b = mak4_image_alpha_bounds(pixels, (int)width, (int)height, 96);
	free(pixels);
	if (!CGRectIsEmpty(b)) {
		side = fmin(fmax(b.size.width, b.size.height), fmin(pw, ph));
		x = fmin(fmax(CGRectGetMidX(b) - side / 2, 0.0), pw - side);
		top = fmin(fmax(CGRectGetMidY(b) - side / 2, 0.0), ph - side);
		sx = image.size.width / pw;
		sy = image.size.height / ph;
		result = NSMakeRect(x * sx, (ph - top - side) * sy,
		    side * sx, side * sy);
	}
	objc_setAssociatedObject(image, &contentKey,
	    [NSValue valueWithRect:result], OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	return result;
}

static NSImage *
sharedFileIcon(NSString *urlString)
{
	static NSMutableDictionary<NSString *, NSImage *> *cache;
	NSString *key;
	NSImage *icon;
	NSURL *url;

	if (!cache)
		cache = [NSMutableDictionary new];
	key = urlString ?: @"";
	icon = cache[key];
	if (icon)
		return icon;
	url = [NSURL URLWithString:key];
	if (url.isFileURL)
		icon = [NSWorkspace.sharedWorkspace iconForFile:url.path];
	else
		icon = [NSWorkspace.sharedWorkspace iconForContentType:
		    [UTType typeWithFilenameExtension:@"webloc"]];
	if (icon) {
		if (cache.count >= 256)
			[cache removeAllObjects];
		cache[key] = icon;
	}
	return icon;
}

@interface MAK4TaskButton : NSButton {
@public
	struct mak4_task_frames frames;
}
@property(nonatomic, copy) NSString *identity;
@property(nonatomic, readonly, strong) NSImage *frameImage, *hoverImage;
@property(nonatomic, strong) NSImage *iconImage;
@property(nonatomic) NSRect iconRect, iconBox;
@property(nonatomic, copy) NSString *badgeText;
@property(nonatomic) struct mak4_badge_colors badgeColors;
@property(nonatomic) CGFloat scale;
@property(nonatomic) BOOL active;
@property(nonatomic, copy) NSMenu *(^contextMenu)(void);
@property(nonatomic, copy) CGFloat (^popupEdge)(void);
@property(nonatomic, copy) BOOL (^topEdge)(void);
@property(nonatomic, readonly) MAK4DockAction dockAction;
- (void)setFrameNormal:(CGImageRef)normal
                 hover:(CGImageRef)hover
                   key:(const struct mak4_task_frame_key *)key;
@end

@implementation MAK4TaskButton {
	NSTrackingArea *_tracking;
	BOOL _hover;
	NSEventModifierFlags _pressModifiers;
	struct mak4_badge_layout _badge;
	struct mak4_badge_text _badgeTextCache;
	NSString *_badgeString;
	NSRect _iconContent;
	CALayer *_frameLayer;
	CALayer *_iconLayer;
	CALayer *_badgeLayer;
	CGImageRef _frameCG[2];
	CGImageRef _iconCG[2];
	CGImageRef _badgeCG;
	NSRect _badgeFrame;
	BOOL _badgeBuilt;
}

- (instancetype)initWithFrame:(NSRect)frame
{
	if ((self = [super initWithFrame:frame])) {
		self.wantsLayer = YES;
		self.layerContentsRedrawPolicy =
		    NSViewLayerContentsRedrawOnSetNeedsDisplay;
		self.bordered = NO;
		self.title = @"";
		self.image = nil;
		self.focusRingType = NSFocusRingTypeNone;
		((NSButtonCell *)self.cell).highlightsBy = NSNoCellMask;
	}
	return self;
}

- (NSImage *)frameImage
{
	return mak4_task_frames_image(&frames, 0);
}

- (NSImage *)hoverImage
{
	return mak4_task_frames_image(&frames, 1);
}

- (void)releaseIconCache
{
	releaseImage(&_iconCG[0]);
	releaseImage(&_iconCG[1]);
}

- (void)releaseBadgeCache
{
	releaseImage(&_badgeCG);
	_badgeFrame = NSZeroRect;
	_badgeBuilt = NO;
}

- (void)dealloc
{
	releaseImage(&_frameCG[0]);
	releaseImage(&_frameCG[1]);
	[self releaseIconCache];
	[self releaseBadgeCache];
	mak4_task_frames_clear(&frames);
	mak4_badge_text_clear(&_badgeTextCache);
	mak4_badge_clear(&_badge);
}

- (void)invalidateBadge
{
	mak4_badge_clear(&_badge);
	_badgeString = nil;
	[self releaseIconCache];
	[self releaseBadgeCache];
}

- (void)setFrameNormal:(CGImageRef)normal
                 hover:(CGImageRef)hover
                   key:(const struct mak4_task_frame_key *)key
{
	if (!mak4_task_frames_set(&frames, key, normal, hover))
		return;
	releaseImage(&_frameCG[0]);
	releaseImage(&_frameCG[1]);
	_frameCG[0] = normal ? CGImageRetain(normal) : NULL;
	_frameCG[1] = hover ? CGImageRetain(hover) : NULL;
	self.needsDisplay = YES;
}

- (void)setIconImage:(NSImage *)image
{
	if (_iconImage == image)
		return;
	_iconImage = image;
	_iconContent = taskIconContent(image);
	[self releaseIconCache];
	self.needsDisplay = YES;
}

- (void)setIconRect:(NSRect)rect
{
	if (NSEqualRects(_iconRect, rect))
		return;
	_iconRect = rect;
	[self invalidateBadge];
	self.needsDisplay = YES;
}

- (void)setIconBox:(NSRect)rect
{
	if (NSEqualRects(_iconBox, rect))
		return;
	_iconBox = rect;
	[self invalidateBadge];
	self.needsDisplay = YES;
}

- (void)setBadgeColors:(struct mak4_badge_colors)colors
{
	if (!memcmp(&_badgeColors, &colors, sizeof(colors)))
		return;
	_badgeColors = colors;
	[self invalidateBadge];
	self.needsDisplay = YES;
}

- (void)setBadgeText:(NSString *)text
{
	if (text == _badgeText || [text isEqual:_badgeText])
		return;
	_badgeText = [text copy];
	[self releaseIconCache];
	[self releaseBadgeCache];
	self.needsDisplay = YES;
}

- (void)setScale:(CGFloat)scale
{
	if (_scale == scale)
		return;
	_scale = scale;
	[self releaseIconCache];
	[self releaseBadgeCache];
	self.needsDisplay = YES;
}

- (void)ensureSublayers
{
	CALayer *root = self.layer;

	if (!root)
		return;
	if (!_frameLayer)
		_frameLayer = makeSublayer(root);
	if (!_iconLayer)
		_iconLayer = makeSublayer(root);
	if (!_badgeLayer)
		_badgeLayer = makeSublayer(root);
}

- (void)updateTrackingAreas
{
	if (!_tracking) {
		NSTrackingAreaOptions opts =
		    NSTrackingMouseEnteredAndExited |
		    NSTrackingActiveAlways |
		    NSTrackingInVisibleRect;
		_tracking = [[NSTrackingArea alloc] initWithRect:NSZeroRect
		    options:opts owner:self userInfo:nil];
		[self addTrackingArea:_tracking];
	}
	[super updateTrackingAreas];
}

- (void)mouseEntered:(NSEvent *)event
{
	(void)event;
	_hover = YES;
	self.needsDisplay = YES;
}

- (void)mouseExited:(NSEvent *)event
{
	(void)event;
	_hover = NO;
	self.needsDisplay = YES;
}

- (const struct mak4_badge_layout *)badgeLayout
{
	CFStringRef text = mak4_badge_text(&_badgeTextCache,
	    (__bridge CFStringRef)_badgeText, NULL);
	NSString *label = (__bridge NSString *)text;

	if (label != _badgeString && ![label isEqual:_badgeString]) {
		struct mak4_task_rect box = {
			NSMinX(_iconBox), NSMinY(_iconBox),
			NSWidth(_iconBox), NSHeight(_iconBox)
		};
		struct mak4_task_icon icon = {
			NSMinX(_iconRect), NSMinY(_iconRect),
			NSWidth(_iconRect)
		};
		if (mak4_badge_prepare(&_badge, text, box, icon, NULL,
		    &_badgeColors)) {
			_badgeString = [label copy];
			[self releaseIconCache];
			[self releaseBadgeCache];
		}
	}
	return &_badge;
}

- (CGImageRef)iconCGForHover:(BOOL)highlighted
{
	NSUInteger slot = highlighted ? 1 : 0;
	CGFloat scale;
	size_t w, h;
	CGContextRef ctx __attribute__((cleanup(releaseContext))) = NULL;
	const struct mak4_badge_layout *badge;

	if (_iconCG[slot])
		return _iconCG[slot];
	if (!_iconImage || NSWidth(_iconRect) <= 0 || NSHeight(_iconRect) <= 0)
		return NULL;
	scale = _scale > 0 ? _scale : 2.0;
	w = (size_t)lround(NSWidth(_iconRect) * scale);
	h = (size_t)lround(NSHeight(_iconRect) * scale);
	if (!w || !h)
		return NULL;
	ctx = mak4_task_art_context(w, h);
	if (!ctx)
		return NULL;
	[NSGraphicsContext saveGraphicsState];
	NSGraphicsContext.currentContext =
	    [NSGraphicsContext graphicsContextWithCGContext:ctx flipped:NO];
	[_iconImage drawInRect:NSMakeRect(0, 0, w, h)
	              fromRect:_iconContent
	             operation:NSCompositingOperationCopy
	              fraction:1.0];
	[NSGraphicsContext restoreGraphicsState];
	if (highlighted)
		mak4_icon_highlight((uint8_t *)CGBitmapContextGetData(ctx),
		    w * h, 0.7);
	badge = [self badgeLayout];
	if (badge->line) {
		CGContextSaveGState(ctx);
		CGContextTranslateCTM(ctx, 0.0, (CGFloat)h);
		CGContextScaleCTM(ctx, scale, -scale);
		CGContextTranslateCTM(ctx, -NSMinX(_iconRect),
		    -NSMinY(_iconRect));
		mak4_badge_cut(ctx, badge);
		CGContextRestoreGState(ctx);
	}
	_iconCG[slot] = CGBitmapContextCreateImage(ctx);
	return _iconCG[slot];
}

- (CGImageRef)badgeCG
{
	const struct mak4_badge_layout *badge = [self badgeLayout];
	CGFloat scale;
	NSRect frame;
	size_t pw, ph;
	CGContextRef ctx __attribute__((cleanup(releaseContext))) = NULL;

	if (_badgeBuilt)
		return _badgeCG;
	_badgeBuilt = YES;
	if (!badge->line)
		return NULL;
	scale = _scale > 0 ? _scale : 2.0;
	frame = NSIntegralRect(NSMakeRect(
	    badge->geometry.badge.x - 1.0,
	    badge->geometry.badge.y - 1.0,
	    badge->geometry.badge.width + 2.0,
	    badge->geometry.badge.height + 2.0));
	pw = (size_t)lround(NSWidth(frame) * scale);
	ph = (size_t)lround(NSHeight(frame) * scale);
	if (!pw || !ph)
		return NULL;
	ctx = mak4_task_art_context(pw, ph);
	if (!ctx)
		return NULL;
	CGContextTranslateCTM(ctx, 0.0, (CGFloat)ph);
	CGContextScaleCTM(ctx, scale, -scale);
	CGContextTranslateCTM(ctx, -NSMinX(frame), -NSMinY(frame));
	mak4_badge_draw(ctx, badge, &_badgeColors);
	_badgeFrame = frame;
	_badgeCG = CGBitmapContextCreateImage(ctx);
	return _badgeCG;
}

- (BOOL)isFlipped
{
	return YES;
}

- (BOOL)isOpaque
{
	return NO;
}

- (BOOL)wantsUpdateLayer
{
	return YES;
}

- (void)layout
{
	[self ensureSublayers];
	self.needsDisplay = YES;
}

- (void)updateLayer
{
	CGFloat scale = _scale > 0 ? _scale : 2.0;
	const struct mak4_badge_layout *badge = [self badgeLayout];
	CGImageRef frameImg = _hover ? _frameCG[1] : _frameCG[0];
	CGImageRef iconImg = [self iconCGForHover:_hover];
	CGImageRef badgeImg = badge->line ? [self badgeCG] : NULL;

	[self ensureSublayers];
	[CATransaction begin];
	[CATransaction setDisableActions:YES];
	_frameLayer.frame = self.bounds;
	_frameLayer.contents = (__bridge id)frameImg;
	_frameLayer.contentsScale = scale;
	_frameLayer.hidden = (frameImg == NULL);

	_iconLayer.frame = _iconRect;
	_iconLayer.contents = (__bridge id)iconImg;
	_iconLayer.contentsScale = scale;
	_iconLayer.hidden = (iconImg == NULL);

	_badgeLayer.frame = _badgeFrame;
	_badgeLayer.contents = (__bridge id)badgeImg;
	_badgeLayer.contentsScale = scale;
	_badgeLayer.hidden = (badgeImg == NULL);
	[CATransaction commit];
}

- (BOOL)acceptsFirstMouse:(NSEvent *)event
{
	(void)event;
	return YES;
}

- (BOOL)isAccessibilitySelected
{
	return self.active;
}

- (void)mouseDown:(NSEvent *)event
{
	if (event.modifierFlags & NSEventModifierFlagControl) {
		[self rightMouseDown:event];
		return;
	}
	_pressModifiers = event.modifierFlags;
	@try {
		[super mouseDown:event];
	} @finally {
		_pressModifiers = 0;
	}
}

- (void)rightMouseDown:(NSEvent *)event
{
	@try {
		NSMenu *menu = self.contextMenu ? self.contextMenu() : nil;
		CGFloat edge;
		NSRect rect;

		if (!menu)
			return;
		ensureTaskMenuImagesVisible(menu);
		mak4_popup_menu_prepare(menu);
		edge = self.popupEdge ? self.popupEdge() : NAN;
		if (isnan(edge) || !self.window) {
			[NSMenu popUpContextMenu:menu withEvent:event
			    forView:self];
			return;
		}
		rect = [self.window convertRectToScreen:
		    [self convertRect:self.bounds toView:nil]];
		mak4_popup_menu_present(menu, NSMinX(rect), edge,
		    self.topEdge && self.topEdge());
	} @catch (NSException *error) {
		fprintf(stderr, "Panel exception (task rightMouseDown): %s\n",
		    error.reason.UTF8String ?: "unknown");
	}
}

- (BOOL)accessibilityPerformShowMenu
{
	@try {
		NSMenu *menu = self.contextMenu ? self.contextMenu() : nil;

		if (!self.enabled || !menu)
			return NO;
		ensureTaskMenuImagesVisible(menu);
		mak4_popup_menu_prepare(menu);
		[menu popUpMenuPositioningItem:nil
		                    atLocation:NSMakePoint(0,
		                        NSHeight(self.bounds))
		                        inView:self];
		return YES;
	} @catch (NSException *error) {
		fprintf(stderr,
		    "Panel exception (task accessibilityPerformShowMenu): %s\n",
		    error.reason.UTF8String ?: "unknown");
		return NO;
	}
}

- (MAK4DockAction)dockAction
{
	NSEventModifierFlags mask =
	    NSEventModifierFlagCommand | NSEventModifierFlagOption;

	return (_pressModifiers & mask) == NSEventModifierFlagCommand ?
	    MAK4DockActionReveal : MAK4DockActionOpen;
}

- (BOOL)withoutPressModifiers:(BOOL (^)(void))fn
{
	NSEventModifierFlags saved = _pressModifiers;

	_pressModifiers = 0;
	@try {
		return fn();
	} @finally {
		_pressModifiers = saved;
	}
}

- (void)performClick:(id)sender
{
	[self withoutPressModifiers:^{
		[super performClick:sender];
		return YES;
	}];
}

- (BOOL)accessibilityPerformPress
{
	return self.enabled && [self withoutPressModifiers:^{
		return [self sendAction:self.action to:self.target];
	}];
}
@end

static BOOL
isLauncher(NSDictionary *item)
{
	return [item[@"bundleIdentifier"] isEqual:@"com.apple.finder"];
}

@implementation MAK4TaskApplet {
	struct mak4_badge_colors _badgeColors;
	MAK4DockItems *_model;
	struct mak4_task_art *_theme;
	NSMutableDictionary<NSString *, MAK4TaskButton *> *_buttons;
	NSMutableDictionary<NSString *, NSImage *> *_icons;
	id _subscription;
	NSArray<NSButton *> *_taskButtons;
	uint64_t _themeRevision;
	struct mak4_task_counts _counts;
}

- (instancetype)initWithAssets:(NSString *)directory
                         model:(MAK4DockItems *)model
{
	if ((self = [super initWithFrame:NSMakeRect(0, 0, 0, 24)])) {
		self.wantsLayer = YES;
		self.layerContentsRedrawPolicy =
		    NSViewLayerContentsRedrawOnSetNeedsDisplay;
		_badgeColors = mak4_badge_colors(NULL);
		_theme = mak4_task_art_open(directory.fileSystemRepresentation);
		_assetsDirectory = [directory copy];
		_model = model;
		_buttons = [NSMutableDictionary new];
		_icons = [NSMutableDictionary new];
		_items = @[];
		_topEdge = YES;
		_popupEdge = NAN;
		self.accessibilityRole = NSAccessibilityGroupRole;
		self.accessibilityLabel = @"Applications";
	}
	return self;
}

- (BOOL)isOpaque
{
	return NO;
}

- (BOOL)wantsUpdateLayer
{
	return YES;
}

- (void)updateLayer
{
}

- (NSArray *)accessibilityChildren
{
	return self.taskButtons;
}

- (NSArray<NSButton *> *)taskButtons
{
	return _taskButtons ?: @[];
}

- (NSUInteger)taskCount
{
	return _counts.tasks;
}

- (void)setAssetsDirectory:(NSString *)directory
{
	struct mak4_task_art *theme;

	if ([_assetsDirectory isEqual:directory])
		return;
	theme = mak4_task_art_open(directory.fileSystemRepresentation);
	_assetsDirectory = [directory copy];
	mak4_task_art_close(_theme);
	_theme = theme;
	++_themeRevision;
	[self invalidateIntrinsicContentSize];
	self.needsLayout = YES;
	self.needsDisplay = YES;
}

- (BOOL)activeItem:(NSDictionary *)item
{
	if (_activePID)
		return _activePID.intValue > 0 &&
		    [item[@"pids"] containsObject:_activePID];
	return [item[@"active"] boolValue];
}

- (void)setActivePID:(NSNumber *)pid
{
	if (_activePID == pid || [_activePID isEqual:pid])
		return;
	_activePID = [pid copy];
	for (NSDictionary *item in _items)
		_buttons[item[@"id"]].active = [self activeItem:item];
	self.needsLayout = YES;
}

- (MAK4TaskButton *)buttonForIdentity:(NSString *)identity
{
	MAK4TaskButton *button = _buttons[identity];
	__weak MAK4TaskApplet *weak;

	if (button)
		return button;
	button = [[MAK4TaskButton alloc] initWithFrame:NSZeroRect];
	button.identity = identity;
	button.target = self;
	button.action = @selector(openTask:);
	weak = self;
	button.contextMenu = ^NSMenu *{
		MAK4TaskApplet *o = weak;
		CGDirectDisplayID did;

		if (!o)
			return nil;
		did = [o.window.screen.deviceDescription[@"NSScreenNumber"]
		    unsignedIntValue];
		if (did && [o->_model respondsToSelector:
		    @selector(contextMenuForItem:displayID:)])
			return [o->_model contextMenuForItem:identity
			                           displayID:did];
		return [o->_model contextMenuForItem:identity];
	};
	button.popupEdge = ^CGFloat{
		MAK4TaskApplet *o = weak;

		return o ? o.popupEdge : NAN;
	};
	button.topEdge = ^BOOL{
		return weak.topEdge;
	};
	_buttons[identity] = button;
	[self addSubview:button];
	return button;
}

- (void)setItems:(NSArray<NSDictionary *> *)items
{
	NSMutableSet *keep;

	if ([_items isEqual:items])
		return;
	_items = [items copy];
	_counts = mak4_task_count_items(_items);
	keep = [NSMutableSet new];
	for (NSDictionary *item in _items) {
		NSString *identity;
		MAK4TaskButton *button;
		NSImage *icon;

		if ([item[@"role"] isEqual:@"spacer"])
			continue;
		identity = item[@"id"];
		[keep addObject:identity];
		button = [self buttonForIdentity:identity];
		button.badgeText = item[@"badge"];
		button.badgeColors = _badgeColors;
		button.active = [self activeItem:item];
		button.toolTip = button.accessibilityLabel = item[@"label"];
		icon = isLauncher(item) ? self.finderIcon : nil;
		if (!icon && !(icon = _icons[identity]) &&
		    (icon = sharedFileIcon(item[@"url"])))
			_icons[identity] = icon;
		button.iconImage = icon;
	}
	for (NSString *identity in [_buttons.allKeys copy]) {
		MAK4TaskButton *removed;

		if ([keep containsObject:identity])
			continue;
		removed = _buttons[identity];
		removed.enabled = NO;
		removed.target = nil;
		removed.action = NULL;
		[removed removeFromSuperview];
		[_buttons removeObjectForKey:identity];
		[_icons removeObjectForKey:identity];
	}
	_taskButtons = mak4_task_button_array(_items, _buttons);
	[self invalidateIntrinsicContentSize];
	self.needsLayout = YES;
}

- (void)setFinderIcon:(NSImage *)icon
{
	_finderIcon = icon;
	for (NSDictionary *item in _items) {
		if (!isLauncher(item))
			continue;
		_buttons[item[@"id"]].iconImage =
		    icon ?: _icons[item[@"id"]];
	}
	self.needsDisplay = YES;
}

- (void)setColorsFile:(NSString *)path
{
	_colorsFile = [path copy];
	_badgeColors = mak4_badge_colors(path.fileSystemRepresentation);
	for (MAK4TaskButton *b in _buttons.allValues) {
		b.badgeColors = _badgeColors;
		b.needsDisplay = YES;
	}
}

- (void)setRenderingScale:(CGFloat)scale
{
	if (scale != 0 && scale != 1 && scale != 2) {
		fprintf(stderr, "Panel: invalid task applet scale %g\n",
		    (double)scale);
		return;
	}
	if (_renderingScale != scale) {
		_renderingScale = scale;
		self.needsLayout = YES;
	}
}

- (void)setTopEdge:(BOOL)top
{
	if (_topEdge == top)
		return;
	_topEdge = top;
	[self invalidateIntrinsicContentSize];
	self.needsLayout = YES;
}

- (void)setLauncherInset:(CGFloat)inset
{
	if (_launcherInset == inset)
		return;
	_launcherInset = inset;
	[self invalidateIntrinsicContentSize];
	self.needsLayout = YES;
}

- (double)launcherSpace
{
	double height, slot, mw;
	struct mak4_task_insets insets;

	if (!_counts.launcher)
		return 0;
	height = NSHeight(self.bounds);
	slot = mak4_task_launcher_width(height, self.launcherInset);
	if (_theme) {
		insets = mak4_task_art_margins(_theme, _topEdge);
		mw = mak4_task_maximum_width(height, insets);
		slot = fmax(slot,
		    mak4_task_icon_box(mw, height, mw, insets).width);
	}
	return slot + MAK4_TASK_APPLET_SPACING;
}

- (NSSize)intrinsicContentSize
{
	struct mak4_task_insets m;
	double height = NSHeight(self.bounds);

	if (!_theme)
		return NSMakeSize(0, height);
	m = mak4_task_art_margins(_theme, _topEdge);
	return NSMakeSize(self.launcherSpace +
	    mak4_task_maximum_width(height, m) * self.taskCount, height);
}

- (CGFloat)minimumContentWidth
{
	struct mak4_task_insets m;

	if (!_theme || NSHeight(self.bounds) <= 0)
		return 0;
	m = mak4_task_art_margins(_theme, _topEdge);
	return self.launcherSpace +
	    mak4_task_minimum_width(NSHeight(self.bounds), m) * self.taskCount;
}

- (void)setFrameSize:(NSSize)size
{
	[super setFrameSize:size];
	[self invalidateIntrinsicContentSize];
	self.needsLayout = YES;
}

- (void)viewDidChangeBackingProperties
{
	[super viewDidChangeBackingProperties];
	self.needsLayout = YES;
}

- (void)layout
{
	struct mak4_task_insets m;
	double height, width, x, launcherSpace, scale;
	struct mak4_task_icon icon;
	struct mak4_task_rect box;

	[super layout];
	if (!_theme)
		return;
	height = NSHeight(self.bounds);
	if (height <= 0)
		return;
	m = mak4_task_art_margins(_theme, _topEdge);
	width = mak4_task_maximum_width(height, m);
	x = 0;
	launcherSpace = self.launcherSpace;
	if (self.taskCount)
		width = fmin(width,
		    fmax(0.0, NSWidth(self.bounds) - launcherSpace) /
		    self.taskCount);
	scale = self.renderingScale ?:
	    self.window.backingScaleFactor ?:
	    NSScreen.mainScreen.backingScaleFactor;
	if (scale != 1 && scale != 2)
		scale = 2;
	icon = mak4_task_icon(width, height, width, m, scale);
	box = mak4_task_icon_box(width, height, width, m);
	for (NSDictionary *item in _items) {
		MAK4TaskButton *button = _buttons[item[@"id"]];
		BOOL launcher = isLauncher(item);
		double slotW = launcher ?
		    launcherSpace - MAK4_TASK_APPLET_SPACING : width;
		double offset = launcher ? (slotW - width) / 2 : 0;

		if (button) {
			unsigned state = launcher ? UINT_MAX :
			    (button.active ? MAK4_TASK_FOCUS :
			    ([item[@"running"] boolValue] ?
			    MAK4_TASK_NORMAL : MAK4_TASK_LAUNCHER));
			struct mak4_task_frame_key key = {
				_themeRevision, state, _topEdge,
				slotW, height, scale
			};

			button.frame = NSMakeRect(x, 0, slotW, height);
			if (!mak4_task_frames_match(&button->frames, &key)) {
				CGImageRef normal
				    __attribute__((cleanup(releaseImage))) =
				    launcher ? NULL :
				    mak4_task_art_image(_theme, _topEdge,
				    state, 0, slotW, height, scale);
				CGImageRef hover
				    __attribute__((cleanup(releaseImage))) =
				    launcher ? NULL :
				    mak4_task_art_image(_theme, _topEdge,
				    state, 1, slotW, height, scale);
				[button setFrameNormal:normal hover:hover
				                   key:&key];
			}
			button.iconBox = NSMakeRect(box.x + offset, box.y,
			    box.width, box.height);
			button.scale = scale;
			button.iconRect = NSMakeRect(icon.x + offset, icon.y,
			    icon.size, icon.size);
		}
		x += launcher ? launcherSpace : width;
	}
}

- (void)openTask:(MAK4TaskButton *)button
{
	MAK4DockAction action;
	__weak MAK4TaskApplet *weak;

	if (_buttons[button.identity] != button)
		return;
	action = button.dockAction;
	if (action == MAK4DockActionOpen && self.activateItem) {
		self.activateItem(button.identity);
		return;
	}
	weak = self;
	[_model performAction:action item:button.identity
	           completion:^(NSError *error) {
		MAK4TaskApplet *o = weak;

		if (error && o.activationFailed)
			o.activationFailed(error);
	}];
}

- (void)start
{
	__weak MAK4TaskApplet *weak;

	if (_subscription)
		return;
	weak = self;
	_subscription = [_model subscribe:^(NSArray *items, NSUInteger rev) {
		(void)rev;
		@try {
			weak.items = items;
		} @catch (NSException *error) {
			fprintf(stderr,
			    "Panel exception (task applet items): %s\n",
			    error.reason.UTF8String ?: "unknown");
		}
	}];
}

- (void)stop
{
	if (_subscription) {
		[_model unsubscribe:_subscription];
		_subscription = nil;
	}
}

- (void)dealloc
{
	mak4_task_art_close(_theme);
	if (_subscription)
		[_model unsubscribe:_subscription];
	for (NSButton *b in _buttons.allValues) {
		b.enabled = NO;
		b.target = nil;
		b.action = NULL;
	}
}
@end
