#import "preview.h"
#import <QuartzCore/QuartzCore.h>
#include <CoreText/CoreText.h>
#include <math.h>
#include <objc/runtime.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../objc.h"
#include "clock-line.h"
#include "clock-renderer.h"
#include "row-geometry.h"
#include "presentation-cache.h"
#include "preview-metrics.h"
#include "../menubar/panel-image.h"
#include "../menubar/panel-geometry.h"
#include "../menubar/surface.h"
#include "../menubar/spaces.h"
#include "../asset-path.h"
#include "../dock/frame.h"

static void
releaseCGImage(CGImageRef *image)
{
	if (*image) {
		CGImageRelease(*image);
		*image = NULL;
	}
}

static NSDictionary *
noPreviewLayerActions(void)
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
			@"backgroundColor": nullAction,
		};
	}
	return actions;
}

@interface MAK4PanelClockView : NSView {
@public
	struct mak4_clock_renderer *renderer;
	CGFloat renderingScale;
	NSUInteger styleGeneration;
}
@end

@implementation MAK4PanelClockView {
	CGImageRef _cachedImage;
	NSString *_cachedTime;
	NSString *_cachedDate;
	NSSize _cachedSize;
	CGFloat _cachedScale;
	CGFloat _cachedContentHeight;
	CGFloat _cachedContentBottom;
	NSUInteger _cachedGeneration;
}

- (instancetype)initWithFrame:(NSRect)frame
{
	if ((self = [super initWithFrame:frame])) {
		self.wantsLayer = YES;
		self.layerContentsRedrawPolicy =
		    NSViewLayerContentsRedrawOnSetNeedsDisplay;
	}
	return self;
}

- (void)dealloc
{
	releaseCGImage(&_cachedImage);
}

- (NSView *)hitTest:(NSPoint)point
{
	(void)point;
	return nil;
}

- (BOOL)isAccessibilityElement
{
	return NO;
}

- (BOOL)isOpaque
{
	return NO;
}

- (BOOL)wantsUpdateLayer
{
	return YES;
}

- (void)setFrameSize:(NSSize)size
{
	[super setFrameSize:size];
	self.needsDisplay = YES;
}

- (void)viewDidChangeBackingProperties
{
	[super viewDidChangeBackingProperties];
	self.needsDisplay = YES;
}

- (void)updateLayer
{
	CALayer *layer = self.layer;
	CGFloat scale;
	NSString *timeStr, *dateStr;
	BOOL same;

	if (!layer)
		return;
	if (!renderer || !renderer->enabled || NSWidth(self.bounds) <= 0 ||
	    NSHeight(self.bounds) <= 0) {
		releaseCGImage(&_cachedImage);
		_cachedTime = nil;
		_cachedDate = nil;
		[CATransaction begin];
		[CATransaction setDisableActions:YES];
		layer.contents = nil;
		[CATransaction commit];
		return;
	}
	scale = renderingScale > 0 ? renderingScale :
	    (self.window.backingScaleFactor > 0 ?
	    self.window.backingScaleFactor :
	    NSScreen.mainScreen.backingScaleFactor);
	if (scale <= 0)
		scale = 2.0;
	timeStr = (__bridge NSString *)renderer->timeText ?: @"";
	dateStr = (__bridge NSString *)renderer->dateText ?: @"";
	same = _cachedImage != NULL &&
	    NSEqualSizes(_cachedSize, self.bounds.size) &&
	    _cachedScale == scale &&
	    _cachedGeneration == styleGeneration &&
	    _cachedContentHeight == renderer->contentHeight &&
	    _cachedContentBottom == renderer->contentBottom &&
	    [_cachedTime isEqual:timeStr] &&
	    [_cachedDate isEqual:dateStr];
	if (!same) {
		size_t pw = (size_t)ceil(NSWidth(self.bounds) * scale);
		size_t ph = (size_t)ceil(NSHeight(self.bounds) * scale);
		CGContextRef ctx;

		releaseCGImage(&_cachedImage);
		if (pw && ph && (ctx = mak4_frame_context(pw, ph))) {
			CGContextScaleCTM(ctx, scale, scale);
			mak4_clock_draw(renderer, ctx, self.bounds,
			    self.bounds, 0);
			_cachedImage = CGBitmapContextCreateImage(ctx);
			CGContextRelease(ctx);
		}
		_cachedTime = [timeStr copy];
		_cachedDate = [dateStr copy];
		_cachedSize = self.bounds.size;
		_cachedScale = scale;
		_cachedContentHeight = renderer->contentHeight;
		_cachedContentBottom = renderer->contentBottom;
		_cachedGeneration = styleGeneration;
	}
	[CATransaction begin];
	[CATransaction setDisableActions:YES];
	layer.actions = noPreviewLayerActions();
	layer.contents = (__bridge id)_cachedImage;
	layer.contentsScale = scale;
	layer.contentsGravity = kCAGravityResize;
	[CATransaction commit];
}
@end

@interface MAK4PanelPreview (Metrics)
- (void)resolveGeometry:(struct mak4_preview_geometry *)out
                  width:(double)width
                 height:(double)height;
@end

static void
resolveGeometry(void *context, double width, double height,
    struct mak4_preview_geometry *out)
{
	[(__bridge MAK4PanelPreview *)context resolveGeometry:out
	                                               width:width
	                                              height:height];
}

static void
panelRequire(BOOL condition, const char *reason)
{
	if (!condition)
		[NSException raise:NSInvalidArgumentException
		            format:@"%s", reason ? reason : "Panel error"];
}

static void
panelCheckedMargins(const char *directory, const char *location, double out[4])
{
	char error[1024] = {0};

	if (!mak4_panel_margins_err(directory, location, out, error,
	    sizeof(error)))
		panelRequire(NO, error[0] ? error : "Panel margins error");
}

static NSImage *
sharedFinderIcon(NSString *path)
{
	static NSString *cachedPath;
	static NSImage *cachedIcon;

	if (cachedIcon && [cachedPath isEqual:path])
		return cachedIcon;
	cachedIcon = [[NSImage alloc] initWithContentsOfFile:path];
	cachedPath = [path copy];
	return cachedIcon;
}

static NSString *
resolveAssetSubdir(NSString *root, const char *role, NSString *fallbackRel)
{
	char dir[PATH_MAX];

	if (mak4_asset_dir(root.fileSystemRepresentation, role, dir,
	    sizeof(dir)))
		return @(dir);
	return [root stringByAppendingPathComponent:fallbackRel];
}

@implementation MAK4PanelPreview {
	MAK4DockItems *_model;
	MAK4TaskApplet *_tasks;
	NSString *_assets;
	NSString *_defaultPanelAssets;
	NSString *_defaultTaskAssets;
	NSString *_lastImageError;
	struct mak4_panel_insets _margins;
	struct mak4_clock_renderer _clock;
	MAK4PanelClockView *_clockView;
	CGImageRef _background;
	CALayer *_backgroundLayer;
	NSSize _backgroundSize;
	NSRect _backgroundRect;
	CGFloat _backgroundScale;
	CGFloat _clockEnd;
	CGFloat _menuStart;
	NSAccessibilityElement *_clockElement;
	struct mak4_clock_label _clockLabel;
	struct mak4_preview_metrics _metrics;
	struct mak4_preview_clock _clockPaint;
	struct mak4_row_cache _row;
	id _subscription;
	id _wakeObserver;
	NSMutableArray *_observers;
	NSTimer *_minute;
	NSUInteger _clockGeneration;
	BOOL _clockDirty;
	BOOL _contentFits;
	BOOL _clockFits;
	BOOL _started;
}

- (instancetype)initWithRoot:(NSString *)root model:(MAK4DockItems *)model
{
	if ((self = [super initWithFrame:NSMakeRect(0, 0, 800, 24)])) {
		double fixed[4];
		NSString *trayDir, *iconsDir, *finderPath;

		self.wantsLayer = YES;
		self.layerContentsRedrawPolicy =
		    NSViewLayerContentsRedrawOnSetNeedsDisplay;
		mak4_clock_init(&_clock);
		_model = model;
		_defaultPanelAssets =
		    resolveAssetSubdir(root, "panel", @"assets/panel");
		_defaultTaskAssets =
		    resolveAssetSubdir(root, "tasks", @"assets/tasks");
		_assets = _defaultPanelAssets;
		panelCheckedMargins(_assets.UTF8String, "top", fixed);
		_margins = (struct mak4_panel_insets){
			(int)lround(fixed[0]), (int)lround(fixed[1]),
			(int)lround(fixed[2]), (int)lround(fixed[3])
		};
		if (model) {
			trayDir =
			    resolveAssetSubdir(root, "tray", @"assets/tray");
			iconsDir =
			    resolveAssetSubdir(root, "icons", @"assets/icons");
			finderPath = [iconsDir stringByAppendingPathComponent:
			    @"places/start-here-kde/256.png"];
			_tasks = [[MAK4TaskApplet alloc]
			    initWithAssets:_defaultTaskAssets model:model];
			_tasks.colorsFile = [trayDir
			    stringByAppendingPathComponent:@"colors"];
			_tasks.finderIcon = sharedFinderIcon(finderPath);
			_tasks.activationFailed = ^(NSError *error) {
				fprintf(stderr, "Panel action: %s\n",
				    error.localizedDescription.UTF8String);
			};
			[self addSubview:_tasks];
			_tasks.items = model.items;
		}
		_clockElement = [NSAccessibilityElement new];
		_clockElement.accessibilityRole = NSAccessibilityStaticTextRole;
		_clockElement.accessibilityLabel = @"Clock";
		_clockElement.accessibilityParent = self;
		_clock.enabled = 1;
		mak4_clock_set_font(&_clock,
		    (__bridge CTFontRef)[NSFont menuBarFontOfSize:14]);
		mak4_clock_set_foreground(&_clock, NSColor.whiteColor.CGColor);
		_clockView = [MAK4PanelClockView new];
		_clockView->renderer = &_clock;
		[self addSubview:_clockView];
		_drawsChrome = YES;
		_drawsBackground = YES;
		self.accessibilityRole = NSAccessibilityGroupRole;
		self.accessibilityLabel = @"Panel preview";
	}
	return self;
}

- (MAK4TaskApplet *)taskApplet
{
	return _tasks;
}

- (void)setRenderingScale:(CGFloat)scale
{
	NSParameterAssert(scale == 0 || scale == 1 || scale == 2);
	if (_renderingScale == scale)
		return;
	_renderingScale = scale;
	_tasks.renderingScale = scale;
	_clockView->renderingScale = scale;
	_clockView.needsDisplay = YES;
	self.needsLayout = YES;
}

- (BOOL)contentFits
{
	return _contentFits;
}

- (NSArray *)accessibilityChildren
{
	struct mak4_space_target target = {0};

	mak4_space_binding(self.window, &target);
	if (target.space && !self.window.onActiveSpace)
		return @[];
	return [super accessibilityChildren];
}

- (CGFloat)menuStart
{
	return _menuStart;
}

- (NSRect)tasksFrame
{
	return _tasks.superview ? _tasks.frame : NSZeroRect;
}

- (void)setDrawsChrome:(BOOL)value
{
	_drawsChrome = value;
	self.drawsBackground = value;
	[self invalidateIntrinsicContentSize];
	self.needsLayout = YES;
	self.needsDisplay = YES;
}

- (void)setDrawsBackground:(BOOL)value
{
	if (_drawsBackground == value)
		return;
	_drawsBackground = value;
	releaseCGImage(&_background);
	self.needsLayout = YES;
	self.needsDisplay = YES;
}

- (void)updateClockStyle
{
	NSDictionary *cfg = _surfaceConfiguration;
	double fontSize = fmin(fmax([cfg[@"fontSize"] ?: @14 doubleValue], 8.0),
	    32.0);
	NSColor *fg = mak4_surface_color(cfg[@"text"], NSColor.whiteColor);

	mak4_clock_set_font(&_clock,
	    (__bridge CTFontRef)[NSFont menuBarFontOfSize:fontSize]);
	mak4_clock_set_foreground(&_clock, fg.CGColor);
	mak4_clock_formats_clear(&_clock.formats);
	mak4_clock_build(&_clock, NAN);
	_clockView->styleGeneration++;
	_clockView.needsDisplay = YES;
	[self updateClockDisplay];
}

- (void)setSurfaceConfiguration:(NSDictionary *)value
{
	NSString *panel;
	const char *location;
	double fixed[4];

	if ([_surfaceConfiguration isEqual:value])
		return;
	panel = value[@"panelAssets"] ?: _defaultPanelAssets;
	location = [value[@"location"] isEqual:@"bottom"] ? "bottom" : "top";
	panelCheckedMargins(panel.UTF8String, location, fixed);
	_tasks.assetsDirectory = value[@"taskAssets"] ?: _defaultTaskAssets;
	_assets = panel;
	_margins = (struct mak4_panel_insets){
		(int)lround(fixed[0]), (int)lround(fixed[1]),
		(int)lround(fixed[2]), (int)lround(fixed[3])
	};
	_surfaceConfiguration = [value copy];
	[self updateClockStyle];
	_metrics.valid = 0;
	releaseCGImage(&_background);
	[self invalidateIntrinsicContentSize];
	self.needsLayout = YES;
	self.needsDisplay = YES;
}

- (void)setMenuEnd:(CGFloat)value
{
	if (_menuEnd != value) {
		_menuEnd = value;
		self.needsLayout = YES;
	}
}

- (void)setStatusStart:(CGFloat)value
{
	if (_statusStart != value) {
		_statusStart = value;
		self.needsLayout = YES;
	}
}

- (void)setStatusWidth:(CGFloat)value
{
	if (_statusWidth != value) {
		_statusWidth = value;
		self.needsLayout = YES;
	}
}

- (struct mak4_row_widths)widths:(const struct mak4_preview_geometry *)geometry
{
	double width = NSWidth(self.bounds);
	double left = geometry->content.left;
	double right = width - geometry->content.right;
	struct mak4_row_widths w = {0};

	w.tasks = _tasks.intrinsicContentSize.width;
	if (_drawsChrome)
		w.clock = _clock.content.width;
	if (_menuEnd > left)
		w.menu = _menuEnd - left;
	if (_statusWidth > 0)
		w.status = _statusWidth;
	else if (_statusStart > 0 && _statusStart < right)
		w.status = right - _statusStart;
	return w;
}

- (const struct mak4_row_cache *)row:(const struct mak4_preview_geometry *)g
{
	double avail = NSWidth(self.bounds) - g->content.left - g->content.right;

	return mak4_row_get(&_row, avail, [self widths:g],
	    _tasks.minimumContentWidth);
}

- (void)setFrameSize:(NSSize)size
{
	[super setFrameSize:size];
	self.needsLayout = YES;
}

- (void)viewDidChangeBackingProperties
{
	[super viewDidChangeBackingProperties];
	self.needsLayout = YES;
}

- (void)resolveGeometry:(struct mak4_preview_geometry *)out
                  width:(double)width
                 height:(double)height
{
	struct mak4_panel_config config =
	    mak4_surface_config(_surfaceConfiguration ?: @{});
	struct mak4_panel_rect display;
	struct mak4_panel_geometry g;

	config.thickness = (int)lround(height) -
	    (config.floating ?
	    2 * (int)round(MAK4_PANEL_FLOATING_GAP * config.floatingness) : 0);
	display = (struct mak4_panel_rect){
		0, 0, (int)lround(width), (int)fmax(900, (int)height * 2)
	};
	g = mak4_panel_layout(config, display, 0, _margins, 0);
	out->frame = (struct mak4_preview_rect){
		g.frame.x, g.frame.y, g.frame.w, g.frame.h
	};
	out->content = (struct mak4_preview_insets){
		g.content.left, g.content.top,
		g.content.right, g.content.bottom
	};
	out->borders = g.borders;
}

- (void)updateClockDisplay
{
	if (mak4_preview_clock_changed(&_clockPaint, _clock.time, _clock.date,
	    _clock.content.width, _clock.content.height, _clock.contentHeight,
	    _clock.contentBottom))
		_clockView.needsDisplay = YES;
}

- (struct mak4_preview_geometry)updateMetrics
{
	double width = NSWidth(self.bounds);
	double height = NSHeight(self.bounds);
	struct mak4_preview_geometry g = *mak4_preview_geometry_get(&_metrics,
	    width, height, resolveGeometry, (__bridge void *)self);
	double contentHeight = height - g.content.top - g.content.bottom;

	_clock.contentBottom = g.content.bottom;
	if (_clock.contentHeight != contentHeight) {
		_clock.contentHeight = contentHeight;
		mak4_clock_build(&_clock, NAN);
	}
	[self updateClockDisplay];
	if (_tasks) {
		NSSize size = _tasks.frame.size;

		_tasks.launcherInset = g.content.top - g.frame.y;
		size.height = g.frame.h;
		if (!NSEqualSizes(size, _tasks.frame.size))
			[_tasks setFrameSize:size];
	}
	return g;
}

- (NSSize)intrinsicContentSize
{
	struct mak4_preview_geometry g = [self updateMetrics];
	const struct mak4_row_cache *row = [self row:&g];

	return NSMakeSize(ceil(row->required) + g.content.left +
	    g.content.right, NSHeight(self.bounds));
}

- (void)layout
{
	double width, height, scale;
	struct mak4_preview_geometry g;
	const struct mak4_row_cache *row;
	struct mak4_row_layout slots;
	CGFloat menuStart, trayRight;
	NSRect bgRect, clockFrame;
	BOOL redraw;
	NSMutableArray *children;

	[super layout];
	width = NSWidth(self.bounds);
	height = NSHeight(self.bounds);
	if (width <= 0 || height < 20)
		return;
	g = [self updateMetrics];
	row = [self row:&g];
	slots = row->layout;
	if (_contentFits && !slots.fits)
		fputs("Panel tasks no longer fit; "
		    "controls are withheld until enough width is available.\n",
		    stderr);
	_contentFits = slots.fits;
	_clockFits = _drawsChrome && row->clock_fits;
	if (_tasks) {
		if (_contentFits) {
			NSRect f = NSMakeRect(
			    g.content.left + slots.tasks.x,
			    height - g.frame.y - g.frame.h,
			    slots.tasks.width, g.frame.h);

			if (!_tasks.superview)
				[self addSubview:_tasks];
			if (!NSEqualRects(f, _tasks.frame))
				_tasks.frame = f;
		} else {
			[_tasks removeFromSuperview];
		}
	}
	_clockEnd = g.content.right;
	menuStart = g.content.left + (slots.fits ?
	    (slots.menu.width > 0 ? slots.menu.x :
	    (slots.tasks.width > 0 ?
	    slots.tasks.x + slots.tasks.width + 4 : 0)) : 0);
	if (_menuStart != menuStart) {
		_menuStart = menuStart;
		if (self.trayChanged)
			dispatch_async(dispatch_get_main_queue(),
			    self.trayChanged);
	}
	bgRect = NSMakeRect(g.frame.x, height - g.frame.y - g.frame.h,
	    g.frame.w, g.frame.h);
	redraw = !NSEqualRects(bgRect, _backgroundRect);
	_backgroundRect = bgRect;
	trayRight = width - g.content.right -
	    (_clockFits ? _clock.content.width + 4 : 0);
	if (trayRight != _trayRight) {
		_trayRight = trayRight;
		if (self.trayChanged)
			dispatch_async(dispatch_get_main_queue(),
			    self.trayChanged);
	}
	_clockElement.accessibilityValue = mak4_panel_clock_label(&_clockLabel,
	    _clock.dateText, _clock.timeText);
	_clockElement.accessibilityFrameInParentSpace =
	    mak4_clock_content_frame(&_clock, self.bounds, _clockEnd);
	clockFrame = NSMakeRect(width - _clockEnd - _clock.content.width, 0,
	    _clock.content.width, height);
	if (!NSEqualRects(_clockView.frame, clockFrame))
		_clockView.frame = clockFrame;
	if (_clockFits) {
		if (!_clockView.superview)
			[self addSubview:_clockView];
	} else {
		[_clockView removeFromSuperview];
	}
	scale = self.renderingScale ?:
	    self.window.backingScaleFactor ?:
	    NSScreen.mainScreen.backingScaleFactor;
	if (scale != 1 && scale != 2)
		scale = 2;
	if (_drawsBackground && (!_background ||
	    !NSEqualSizes(_backgroundSize, self.bounds.size) ||
	    _backgroundScale != scale)) {
		char error[1024];
		CGImageRef image = mak4_panel_image(_assets.UTF8String, "top",
		    g.borders, g.frame.w, g.frame.h, scale,
		    error, sizeof(error));

		if (!image) {
			NSString *message = [NSString stringWithUTF8String:error];

			if (![_lastImageError isEqual:message])
				fprintf(stderr, "Panel artwork: %s\n", error);
			_lastImageError = message;
			releaseCGImage(&_background);
			[_tasks removeFromSuperview];
			_contentFits = NO;
			_clockFits = NO;
			[_clockView removeFromSuperview];
			self.accessibilityChildren = @[];
			self.needsDisplay = YES;
			return;
		}
		_lastImageError = nil;
		releaseCGImage(&_background);
		_background = image;
		_backgroundSize = self.bounds.size;
		_backgroundScale = scale;
		redraw = YES;
	}
	children = [NSMutableArray new];
	if (_contentFits && _tasks)
		[children addObject:_tasks];
	if (_clockFits)
		[children addObject:_clockElement];
	self.accessibilityChildren = children;
	if (redraw)
		self.needsDisplay = YES;
}

- (BOOL)acceptsFirstMouse:(NSEvent *)event
{
	(void)event;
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

- (void)updateLayer
{
	CALayer *layer = self.layer;
	CGFloat scale;

	if (!layer)
		return;
	scale = _backgroundScale > 0 ? _backgroundScale : 1.0;
	[CATransaction begin];
	[CATransaction setDisableActions:YES];
	if (layer.backgroundColor)
		layer.backgroundColor = nil;
	if (!_drawsBackground || !_background) {
		layer.contents = nil;
		_backgroundLayer.hidden = YES;
		_backgroundLayer.contents = nil;
	} else if (NSEqualRects(_backgroundRect, self.bounds)) {
		_backgroundLayer.hidden = YES;
		_backgroundLayer.contents = nil;
		layer.contents = (__bridge id)_background;
		layer.contentsScale = scale;
		layer.contentsGravity = kCAGravityResize;
	} else {
		layer.contents = nil;
		if (!_backgroundLayer) {
			_backgroundLayer = [CALayer layer];
			_backgroundLayer.actions = noPreviewLayerActions();
			_backgroundLayer.contentsGravity = kCAGravityResize;
			[layer insertSublayer:_backgroundLayer atIndex:0];
		}
		_backgroundLayer.frame = _backgroundRect;
		_backgroundLayer.contents = (__bridge id)_background;
		_backgroundLayer.contentsScale = scale;
		_backgroundLayer.hidden = NO;
	}
	[CATransaction commit];
}

- (void)scheduleMinute
{
	__weak MAK4PanelPreview *weak;
	NSTimeInterval delay;

	[_minute invalidate];
	_minute = nil;
	if (!_started)
		return;
	weak = self;
	delay = fmax(0.05, 60.0 - fmod(NSDate.date.timeIntervalSince1970, 60.0));
	_minute = [NSTimer timerWithTimeInterval:delay repeats:NO
	    block:^(NSTimer *timer) {
		(void)timer;
		[weak clockChanged];
	}];
	[NSRunLoop.mainRunLoop addTimer:_minute forMode:NSRunLoopCommonModes];
}

- (void)clockChanged
{
	mak4_clock_build(&_clock, NAN);
	[self updateClockDisplay];
	[self invalidateIntrinsicContentSize];
	self.needsLayout = YES;
	[self scheduleMinute];
}

- (void)clockPreferencesChanged
{
	NSUInteger generation;
	__weak MAK4PanelPreview *weak;

	if (_clockDirty || !_started)
		return;
	_clockDirty = YES;
	generation = _clockGeneration;
	weak = self;
	dispatch_async(dispatch_get_main_queue(), ^{
		MAK4PanelPreview *owner = weak;

		if (!owner || owner->_clockGeneration != generation)
			return;
		owner->_clockDirty = NO;
		if (owner->_started) {
			mak4_clock_formats_clear(&owner->_clock.formats);
			[owner clockChanged];
		}
	});
}

- (void)start
{
	__weak MAK4PanelPreview *weak;
	NSArray<NSString *> *names;

	if (_started)
		return;
	_started = YES;
	weak = self;
	if (_model) {
		_subscription = [_model subscribe:^(NSArray *items,
		    NSUInteger generation) {
			MAK4PanelPreview *owner = weak;

			(void)generation;
			if (owner) {
				owner->_tasks.items = items;
				owner.needsLayout = YES;
			}
		}];
	}
	_observers = [NSMutableArray new];
	names = @[
		NSCurrentLocaleDidChangeNotification,
		NSSystemTimeZoneDidChangeNotification,
		NSSystemClockDidChangeNotification,
	];
	for (NSString *name in names) {
		id obs = [NSNotificationCenter.defaultCenter
		    addObserverForName:name
		                object:nil
		                 queue:NSOperationQueue.mainQueue
		            usingBlock:^(NSNotification *note) {
			(void)note;
			[weak clockPreferencesChanged];
		}];
		[_observers addObject:obs];
	}
	_wakeObserver = [NSWorkspace.sharedWorkspace.notificationCenter
	    addObserverForName:NSWorkspaceDidWakeNotification
	                object:nil
	                 queue:NSOperationQueue.mainQueue
	            usingBlock:^(NSNotification *note) {
		(void)note;
		[weak clockPreferencesChanged];
	}];
	[self clockChanged];
}

- (void)stopObservers
{
	if (_subscription) {
		[_model unsubscribe:_subscription];
		_subscription = nil;
	}
	[_minute invalidate];
	_minute = nil;
	for (id observer in _observers)
		[NSNotificationCenter.defaultCenter removeObserver:observer];
	_observers = nil;
	if (_wakeObserver) {
		[NSWorkspace.sharedWorkspace.notificationCenter
		    removeObserver:_wakeObserver];
		_wakeObserver = nil;
	}
}

- (void)stop
{
	_started = NO;
	++_clockGeneration;
	_clockDirty = NO;
	[self stopObservers];
}

- (void)dealloc
{
	releaseCGImage(&_background);
	mak4_clock_destroy(&_clock);
	mak4_panel_clock_label_clear(&_clockLabel);
	mak4_preview_clock_clear(&_clockPaint);
	[self stopObservers];
}
@end

void
runUntilStopped(double duration)
{
	static const int sigs[3] = {SIGINT, SIGTERM, SIGHUP};
	void (*old[3])(int);
	dispatch_source_t srcs[3];
	void (^stop)(void) = ^{
		NSEvent *ev = [NSEvent
		    otherEventWithType:NSEventTypeApplicationDefined
		              location:NSZeroPoint
		         modifierFlags:0
		             timestamp:0
		          windowNumber:0
		               context:nil
		               subtype:0
		                 data1:0
		                 data2:0];
		[NSApp stop:nil];
		[NSApp postEvent:ev atStart:NO];
	};
	NSTimer *expiry = nil;

	for (int i = 0; i < 3; i++) {
		old[i] = signal(sigs[i], SIG_IGN);
		srcs[i] = dispatch_source_create(DISPATCH_SOURCE_TYPE_SIGNAL,
		    (uintptr_t)sigs[i], 0, dispatch_get_main_queue());
		dispatch_source_set_event_handler(srcs[i], stop);
		dispatch_resume(srcs[i]);
	}
	if (duration > 0) {
		expiry = [NSTimer timerWithTimeInterval:duration repeats:NO
		    block:^(NSTimer *timer) {
			(void)timer;
			stop();
		}];
		[NSRunLoop.mainRunLoop addTimer:expiry
		                        forMode:NSRunLoopCommonModes];
	}
	[NSApp run];
	[expiry invalidate];
	for (int i = 0; i < 3; i++) {
		dispatch_source_cancel(srcs[i]);
		signal(sigs[i], old[i]);
	}
}

int
runPanelPreview(NSString *root, int height, double duration)
{
	NSScreen *screen;
	NSRect visible, frame;
	MAK4DockItems *model;
	MAK4PanelPreview *view;
	NSPanel *window;
	NSNumber *display;
	id observer;

	panelRequire(height >= 20 && height <= 256,
	    "Preview height must be 20..256 points");
	[NSApplication sharedApplication];
	[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
	screen = NSScreen.mainScreen;
	panelRequire(screen != nil, "No display available");
	visible = screen.visibleFrame;
	model = [MAK4DockItems new];
	view = [[MAK4PanelPreview alloc] initWithRoot:root model:model];
	frame = NSMakeRect(NSMinX(visible), NSMaxY(visible) - height,
	    NSWidth(visible), height);
	window = [[NSPanel alloc]
	    initWithContentRect:frame
	              styleMask:NSWindowStyleMaskBorderless |
	                        NSWindowStyleMaskNonactivatingPanel
	                backing:NSBackingStoreBuffered
	                  defer:NO];
	window.releasedWhenClosed = NO;
	window.hidesOnDeactivate = NO;
	window.opaque = NO;
	window.hasShadow = NO;
	window.backgroundColor = NSColor.clearColor;
	window.level = NSFloatingWindowLevel;
	window.collectionBehavior =
	    NSWindowCollectionBehaviorMoveToActiveSpace |
	    NSWindowCollectionBehaviorFullScreenAuxiliary |
	    NSWindowCollectionBehaviorStationary |
	    NSWindowCollectionBehaviorIgnoresCycle;
	window.contentView = view;
	[view start];
	[view layoutSubtreeIfNeeded];
	if (!view.contentFits) {
		[view stop];
		[window close];
		fputs("Panel tasks do not fit this display at the requested "
		    "height. Try a smaller height.\n", stderr);
		return 1;
	}
	display = screen.deviceDescription[@"NSScreenNumber"];
	observer = [NSNotificationCenter.defaultCenter
	    addObserverForName:
	        NSApplicationDidChangeScreenParametersNotification
	                object:nil
	                 queue:NSOperationQueue.mainQueue
	            usingBlock:^(NSNotification *note) {
		NSScreen *target = nil;
		NSRect area;

		(void)note;
		for (NSScreen *cand in NSScreen.screens) {
			if ([cand.deviceDescription[@"NSScreenNumber"]
			    isEqual:display]) {
				target = cand;
				break;
			}
		}
		target = target ?: NSScreen.mainScreen;
		if (!target)
			return;
		area = target.visibleFrame;
		[window setFrame:NSMakeRect(NSMinX(area),
		    NSMaxY(area) - height, NSWidth(area), height) display:YES];
		view.needsLayout = YES;
	}];
	[window orderFrontRegardless];
	fputs("KDE task/clock preview is running below the native menu bar.\n"
	    "Click an app to open/reopen; Command-click a file target to "
	    "reveal it in Finder.\n"
	    "Stop with Ctrl-C in this terminal. Native Dock/menu/status "
	    "services remain active.\n", stderr);
	runUntilStopped(duration);
	[NSNotificationCenter.defaultCenter removeObserver:observer];
	[view stop];
	[window orderOut:nil];
	[window close];
	mak4_panel_cache_clear();
	return 0;
}
