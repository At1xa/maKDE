#import <AppKit/AppKit.h>
#import <ApplicationServices/ApplicationServices.h>
#import <CoreText/CoreText.h>
#import <QuartzCore/QuartzCore.h>
#include <math.h>
#include <objc/runtime.h>
#include <stdint.h>

#include "ax-menu-view.h"
#include "menu-actions.h"
#include "../menubar/remote.h"

static NSDictionary *
noMenuLayerActions(void)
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

@implementation MAK4AXMenuView {
	struct mak4_menu_actions *_actions;
	NSMutableArray *_items;
	NSMutableArray<CALayer *> *_itemLayers;
	NSMutableArray *_normalImages;
	NSMutableArray *_highlightImages;
	CGFloat _cachedScale;
	NSArray *_owner;
	NSString *_port;
	NSInteger _sourceWindow, _open, _hovered;
}

@synthesize font = _font, foreground = _foreground,
    highlightedText = _highlightedText;

- (instancetype)initWithFrame:(NSRect)frame
{
	if ((self = [super initWithFrame:frame])) {
		self.wantsLayer = YES;
		self.layerContentsRedrawPolicy =
		    NSViewLayerContentsRedrawOnSetNeedsDisplay;
		_items = [NSMutableArray new];
		_itemLayers = [NSMutableArray new];
		_normalImages = [NSMutableArray new];
		_highlightImages = [NSMutableArray new];
		_hovered = _open = -1;
		if (!(_actions = mak4_menu_actions_create(NULL)))
			return nil;
	}
	return self;
}

- (void)dealloc { mak4_menu_actions_free(_actions); }
- (BOOL)isOpaque { return NO; }
- (BOOL)wantsUpdateLayer { return YES; }
- (BOOL)isAccessibilityElement { return NO; }
- (BOOL)acceptsFirstMouse:(NSEvent *)event { (void)event; return YES; }
- (BOOL)showsOwner { return _owner != nil; }
- (NSArray *)menuItems { return _items; }
- (void)cancelMenu { mak4_menu_actions_cancel(_actions); }
- (void)finishMenuWork { mak4_menu_actions_wait(_actions, dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC)); }

- (void)invalidateImages
{
	[_normalImages removeAllObjects];
	[_highlightImages removeAllObjects];
	self.needsDisplay = YES;
}

- (void)setFont:(NSFont *)font
{
	if (_font == font || [_font isEqual:font])
		return;
	_font = font;
	[self invalidateImages];
}

- (void)setForeground:(NSColor *)foreground
{
	if (_foreground == foreground || [_foreground isEqual:foreground])
		return;
	_foreground = foreground;
	[self invalidateImages];
}

- (void)setHighlightedText:(NSColor *)highlightedText
{
	if (_highlightedText == highlightedText ||
	    [_highlightedText isEqual:highlightedText])
		return;
	_highlightedText = highlightedText;
	[self invalidateImages];
}

- (void)setFrameSize:(NSSize)size
{
	CGFloat prevHeight = NSHeight(self.bounds);

	[super setFrameSize:size];
	if (size.height != prevHeight)
		[self invalidateImages];
}

- (void)viewDidChangeBackingProperties
{
	[super viewDidChangeBackingProperties];
	self.needsDisplay = YES;
}

- (NSView *)hitTest:(NSPoint)point {
	NSPoint local = [self convertPoint:point fromView:self.superview];
	for (NSDictionary *item in _items)
		if (NSPointInRect(local, [item[@"rect"] rectValue])) return self;
	return nil;
}

- (CGFloat)menuEnd {
	NSDictionary *last = _items.lastObject;
	return last ? NSMaxX([last[@"rect"] rectValue]) : 0;
}

- (void)clear {
	[self cancelMenu];
	_owner = nil; _port = nil; _open = -1;
	if (!_items.count && !_itemLayers.count) return;
	[_items removeAllObjects];
	for (CALayer *layer in _itemLayers)
		[layer removeFromSuperlayer];
	[_itemLayers removeAllObjects];
	[_normalImages removeAllObjects];
	[_highlightImages removeAllObjects];
	_hovered = -1;
	[self updateTrackingAreas];
	self.needsDisplay = YES;
}

- (void)showOwnerTitles:(NSArray *)titles port:(NSString *)port
                 window:(NSInteger)window open:(NSInteger)open offset:(CGFloat)offset {
	CGFloat height = NSHeight(self.superview.bounds);
	NSArray *key = @[titles ?: @[], port ?: @"", @(window), @(open), @(offset), @(height)];
	NSPoint pointer;
	if ([_owner isEqual:key]) return;
	if (_owner) {
		int same = 1;
		for (NSUInteger i = 0; same && i < key.count; i++)
			same = i == 3 || [_owner[i] isEqual:key[i]];
		if (same) {
			_open = open;
			_owner = key;
			self.needsDisplay = YES;
			return;
		}
	}
	[self clear];
	for (NSUInteger i = 0; i < titles.count; i++) {
		NSDictionary *t = titles[i];
		NSRect rect = NSMakeRect([t[@"x"] doubleValue] + offset, 0, [t[@"width"] doubleValue], height);
		[_items addObject:@{@"index": @(i), @"title": t[@"title"] ?: @"",
		    @"enabled": t[@"enabled"] ?: @YES, @"rect": [NSValue valueWithRect:rect]}];
	}
	_owner = key; _port = [port copy]; _sourceWindow = window; _open = open;
	pointer = self.window ?
	    [self convertPoint:self.window.mouseLocationOutsideOfEventStream fromView:nil] : NSMakePoint(-1, -1);
	for (NSUInteger i = 0; i < _items.count; i++)
		if (NSPointInRect(pointer, [_items[i][@"rect"] rectValue])) _hovered = (NSInteger)i;
	[self updateTrackingAreas];
	self.needsDisplay = YES;
}

- (void)showItems:(NSArray *)items {
	double x = self.contentLeft;
	NSFont *font = _font ?: [NSFont menuBarFontOfSize:14];
	items = [items copy];
	[self clear];
	for (NSDictionary *item in items) {
		double width = ceil([item[@"title"] sizeWithAttributes:@{NSFontAttributeName: font}].width) + 12;
		NSMutableDictionary *local = [item mutableCopy];
		local[@"rect"] = [NSValue valueWithRect:NSMakeRect(x, 0, width, NSHeight(self.bounds))];
		[_items addObject:local];
		x += width;
	}
	[self updateTrackingAreas];
	self.needsDisplay = YES;
}

- (void)updateTrackingAreas {
	for (NSTrackingArea *area in self.trackingAreas)
		if (area.owner == self) [self removeTrackingArea:area];
	for (NSUInteger i = 0; i < _items.count; i++)
		[self addTrackingArea:[[NSTrackingArea alloc] initWithRect:[_items[i][@"rect"] rectValue]
		    options:NSTrackingMouseEnteredAndExited | NSTrackingActiveAlways
		    owner:self userInfo:@{@"index": @(i)}]];
	[super updateTrackingAreas];
}

- (void)mouseEntered:(NSEvent *)event {
	_hovered = [event.trackingArea.userInfo[@"index"] integerValue];
	self.needsDisplay = YES;
}

- (void)mouseExited:(NSEvent *)event {
	if (_hovered == [event.trackingArea.userInfo[@"index"] integerValue]) {
		_hovered = -1;
		self.needsDisplay = YES;
	}
}

- (id)imageForItemAtIndex:(NSUInteger)index
              highlighted:(BOOL)highlighted
                    scale:(CGFloat)scale
{
	NSMutableArray *cache = highlighted ? _highlightImages : _normalImages;
	id cached;
	NSDictionary *item;
	NSRect rect;
	size_t pw, ph;
	CGColorSpaceRef cs;
	CGContextRef ctx;
	NSFont *font;
	NSColor *fg, *color;
	NSAttributedString *text;
	CTLineRef line;
	CGFloat ascent, descent;
	CGImageRef img;

	while (cache.count < _items.count)
		[cache addObject:NSNull.null];
	cached = cache[index];
	if (cached != NSNull.null)
		return cached;
	item = _items[index];
	rect = [item[@"rect"] rectValue];
	pw = (size_t)ceil(NSWidth(rect) * scale);
	ph = (size_t)ceil(NSHeight(rect) * scale);
	if (!pw || !ph)
		return nil;
	cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
	ctx = CGBitmapContextCreate(NULL, pw, ph, 8, pw * 4, cs,
	    (CGBitmapInfo)kCGImageAlphaPremultipliedLast);
	CGColorSpaceRelease(cs);
	if (!ctx)
		return nil;
	font = _font ?: [NSFont menuBarFontOfSize:14];
	fg = _foreground ?: NSColor.whiteColor;
	color = highlighted ? (_highlightedText ?: fg) : fg;
	text = [[NSAttributedString alloc]
	    initWithString:item[@"title"] ?: @""
	        attributes:@{
		    NSFontAttributeName: font,
		    NSForegroundColorAttributeName: color,
		}];
	line = CTLineCreateWithAttributedString((__bridge CFAttributedStringRef)text);
	CTLineGetTypographicBounds(line, &ascent, &descent, NULL);
	CGContextScaleCTM(ctx, scale, scale);
	CGContextSetTextMatrix(ctx, CGAffineTransformIdentity);
	CGContextSetTextPosition(ctx, 6.0,
	    round((NSHeight(rect) - ascent - descent) / 2.0 + descent));
	CTLineDraw(line, ctx);
	CFRelease(line);
	img = CGBitmapContextCreateImage(ctx);
	CGContextRelease(ctx);
	if (!img)
		return nil;
	cached = CFBridgingRelease(img);
	cache[index] = cached;
	return cached;
}

- (void)updateLayer
{
	CALayer *root = self.layer;
	CGFloat scale;

	if (!root)
		return;
	scale = self.window.backingScaleFactor ?:
	    NSScreen.mainScreen.backingScaleFactor;
	if (scale <= 0)
		scale = 2.0;
	if (_cachedScale != scale) {
		[_normalImages removeAllObjects];
		[_highlightImages removeAllObjects];
		_cachedScale = scale;
	}
	[CATransaction begin];
	[CATransaction setDisableActions:YES];
	while (_itemLayers.count > _items.count) {
		[_itemLayers.lastObject removeFromSuperlayer];
		[_itemLayers removeLastObject];
	}
	while (_itemLayers.count < _items.count) {
		CALayer *layer = [CALayer layer];
		layer.actions = noMenuLayerActions();
		layer.contentsGravity = kCAGravityResize;
		[root addSublayer:layer];
		[_itemLayers addObject:layer];
	}
	for (NSUInteger i = 0; i < _items.count; i++) {
		NSDictionary *item = _items[i];
		NSRect rect = [item[@"rect"] rectValue];
		BOOL enabled = [item[@"enabled"] boolValue];
		BOOL highlighted = enabled &&
		    ((NSInteger)i == _hovered || (NSInteger)i == _open);
		CALayer *layer = _itemLayers[i];

		layer.frame = rect;
		layer.contents = [self imageForItemAtIndex:i
		                               highlighted:highlighted
		                                     scale:scale];
		layer.contentsScale = scale;
		layer.opacity = enabled ? 1.0f : 0.45f;
	}
	[CATransaction commit];
}

- (void)mouseDown:(NSEvent *)event {
	NSPoint point = [self convertPoint:event.locationInWindow fromView:nil];
	for (NSDictionary *item in _items) {
		if (!NSPointInRect(point, [item[@"rect"] rectValue]) || ![item[@"enabled"] boolValue]) continue;
		if (item[@"index"])
			mak4_remote_command(_port, "remote-open",
			    [NSString stringWithFormat:@"%ld %ld %.6f", (long)_sourceWindow,
			        (long)[item[@"index"] integerValue], event.timestamp]);
		else
			mak4_menu_actions_press(_actions, (__bridge AXUIElementRef)item[@"element"]);
		return;
	}
}
@end
