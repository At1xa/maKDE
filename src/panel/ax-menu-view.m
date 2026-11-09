#import <AppKit/AppKit.h>
#import <ApplicationServices/ApplicationServices.h>
#import <CoreText/CoreText.h>
#include <objc/runtime.h>
#include <stdint.h>

#include "ax-menu-view.h"
#include "menu-actions.h"
#include "menu-query.h"
#include "../menubar/remote.h"

@implementation MAK4AXMenuView {
	struct mak4_menu_query *_query;
	struct mak4_menu_actions *_actions;
	NSMutableArray *_items;
	NSArray *_owner;
	NSString *_port;
	NSInteger _sourceWindow, _open, _hovered;
}

- (instancetype)initWithFrame:(NSRect)frame
{
	if ((self = [super initWithFrame:frame])) {
		_items = [NSMutableArray new];
		_hovered = _open = -1;
		_actions = mak4_menu_actions_create(NULL);
		if (!_actions)
			return nil;
	}
	return self;
}

- (void)dealloc
{
	mak4_menu_query_stop(_query);
	mak4_menu_actions_free(_actions);
}

- (BOOL)isAccessibilityElement { return NO; }
- (BOOL)acceptsFirstMouse:(NSEvent *)event { (void)event; return YES; }
- (BOOL)showsOwner { return _owner != nil; }
- (NSArray *)menuItems { return _items; }

- (NSView *)hitTest:(NSPoint)point
{
	NSPoint local = [self convertPoint:point fromView:self.superview];

	for (NSDictionary *item in _items)
		if (NSPointInRect(local, [item[@"rect"] rectValue]))
			return self;
	return nil;
}

- (CGFloat)menuEnd
{
	NSDictionary *last = _items.lastObject;

	return last ? NSMaxX([last[@"rect"] rectValue]) : 0;
}

- (void)cancelMenu
{
	mak4_menu_actions_cancel(_actions);
}

- (void)finishMenuWork
{
	mak4_menu_actions_wait(_actions,
	    dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC));
}

- (void)clear
{
	mak4_menu_query_stop(_query);
	_query = NULL;
	[self cancelMenu];
	_owner = nil;
	_port = nil;
	_open = -1;
	if (!_items.count)
		return;
	[_items removeAllObjects];
	_hovered = -1;
	[self updateTrackingAreas];
	self.needsDisplay = YES;
}

- (void)showOwnerTitles:(NSArray *)titles port:(NSString *)port
                window:(NSInteger)window open:(NSInteger)open
                offset:(CGFloat)offset
{
	CGFloat height = NSHeight(self.superview.bounds);
	NSArray *key = @[titles ?: @[], port ?: @"", @(window), @(open),
	    @(offset), @(height)];
	NSUInteger i;
	NSPoint pointer;
	int same;

	if ([_owner isEqual:key])
		return;
	/* Opening a menu changes only the highlighted title. */
	if (_owner) {
		same = 1;
		for (i = 0; same && i < key.count; i++)
			same = i == 3 || [_owner[i] isEqual:key[i]];
		if (same) {
			NSInteger indices[2] = {_open, open}, index;

			for (i = 0; i < 2; i++) {
				index = indices[i];
				if (index >= 0 && (NSUInteger)index < _items.count)
					[self setNeedsDisplayInRect:
					    [_items[(NSUInteger)index][@"rect"] rectValue]];
			}
			_open = open;
			_owner = key;
			return;
		}
	}
	[self clear];
	for (i = 0; i < titles.count; i++) {
		NSDictionary *title = titles[i];
		NSRect rect = NSMakeRect([title[@"x"] doubleValue] + offset,
		    0, [title[@"width"] doubleValue], height);

		[_items addObject:@{@"index": @(i),
		    @"title": title[@"title"] ?: @"",
		    @"enabled": title[@"enabled"] ?: @YES,
		    @"rect": [NSValue valueWithRect:rect]}];
	}
	_owner = key;
	_port = [port copy];
	_sourceWindow = window;
	_open = open;
	/* New tracking areas need not produce an entry for a stationary pointer. */
	pointer = self.window ? [self convertPoint:
	    self.window.mouseLocationOutsideOfEventStream fromView:nil] :
	    NSMakePoint(-1, -1);
	for (i = 0; i < _items.count; i++)
		if (NSPointInRect(pointer, [_items[i][@"rect"] rectValue]))
			_hovered = (NSInteger)i;
	[self updateTrackingAreas];
	self.needsDisplay = YES;
}

- (void)showApplication:(pid_t)pid screen:(NSRect)screen
{
	[self showApplication:pid screen:screen finished:nil];
}

- (void)showApplication:(pid_t)pid screen:(NSRect)screen
              finished:(void (^)(void))finished
{
	__weak MAK4AXMenuView *weak = self;

	(void)screen;
	[self clear];
	_query = mak4_menu_query_start(pid, AXUIElementCopyAttributeValue,
	    ^(CFArrayRef items) {
		MAK4AXMenuView *owner = weak;

		if (!owner)
			return;
		[owner showItems:(__bridge NSArray *)items];
		if (finished)
			finished();
	    });
}

- (void)showItems:(NSArray *)items
{
	double x = self.contentLeft;

	items = [items copy];
	[self clear];
	for (NSDictionary *item in items) {
		double width = ceil([item[@"title"] sizeWithAttributes:
		    @{NSFontAttributeName: self.font}].width) + 12;
		NSMutableDictionary *local = [item mutableCopy];

		/* MenuDelegate.qml gives each title six points on either side. */
		local[@"rect"] = [NSValue valueWithRect:
		    NSMakeRect(x, 0, width, NSHeight(self.bounds))];
		[_items addObject:local];
		x += width;
	}
	[self updateTrackingAreas];
	self.needsDisplay = YES;
}

- (void)updateTrackingAreas
{
	NSUInteger i;

	for (NSTrackingArea *area in self.trackingAreas)
		if (area.owner == self)
			[self removeTrackingArea:area];
	for (i = 0; i < _items.count; i++)
		[self addTrackingArea:[[NSTrackingArea alloc]
		    initWithRect:[_items[i][@"rect"] rectValue]
		    options:NSTrackingMouseEnteredAndExited | NSTrackingActiveAlways
		    owner:self userInfo:@{@"index": @(i)}]];
	[super updateTrackingAreas];
}

- (void)mouseEntered:(NSEvent *)event
{
	_hovered = [event.trackingArea.userInfo[@"index"] integerValue];
	self.needsDisplay = YES;
}

- (void)mouseExited:(NSEvent *)event
{
	if (_hovered == [event.trackingArea.userInfo[@"index"] integerValue]) {
		_hovered = -1;
		self.needsDisplay = YES;
	}
}

- (void)drawRect:(NSRect)dirty
{
	CGContextRef context = NSGraphicsContext.currentContext.CGContext;
	NSUInteger i;

	CGContextSaveGState(context);
	CGContextSetTextMatrix(context, CGAffineTransformIdentity);
	for (i = 0; i < _items.count; i++) {
		NSDictionary *item = _items[i];
		NSRect rect = [item[@"rect"] rectValue];
		NSAttributedString *text;
		CTLineRef line;
		CGFloat ascent, descent;
		int enabled, highlighted;

		if (!NSIntersectsRect(rect, dirty))
			continue;
		enabled = [item[@"enabled"] boolValue];
		highlighted = enabled && ((NSInteger)i == _hovered ||
		    (NSInteger)i == _open);
		text = [[NSAttributedString alloc]
		    initWithString:item[@"title"] attributes:@{
		    NSFontAttributeName: self.font,
		    NSForegroundColorAttributeName: highlighted ?
		    self.highlightedText : self.foreground}];
		line = CTLineCreateWithAttributedString(
		    (__bridge CFAttributedStringRef)text);
		CTLineGetTypographicBounds(line, &ascent, &descent, NULL);
		CGContextSetAlpha(context, enabled ? 1 : .45);
		CGContextSetTextPosition(context, NSMinX(rect) + 6,
		    round((NSHeight(self.bounds) - ascent - descent) / 2 + descent));
		CTLineDraw(line, context);
		CFRelease(line);
	}
	CGContextRestoreGState(context);
}

- (void)mouseDown:(NSEvent *)event
{
	NSPoint point = [self convertPoint:event.locationInWindow fromView:nil];

	for (NSDictionary *item in _items) {
		if (!NSPointInRect(point, [item[@"rect"] rectValue]) ||
		    ![item[@"enabled"] boolValue])
			continue;
		if (item[@"index"]) {
			mak4_remote_command(_port, "remote-open",
			    [NSString stringWithFormat:@"%ld %ld %.6f",
			    (long)_sourceWindow, (long)[item[@"index"] integerValue],
			    event.timestamp]);
			return;
		}
		mak4_menu_actions_press(_actions,
		    (__bridge AXUIElementRef)item[@"element"]);
		return;
	}
}
@end
