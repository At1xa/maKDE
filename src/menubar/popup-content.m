#import <AppKit/AppKit.h>

#include "popup-place.h"
#include "popup-content.h"

struct PopupMargin
mak4_popup_content(NSWindow *window, int *ready)
{
	NSView *root = window.contentView;
	NSRect bounds, content = NSZeroRect, frame;
	CGFloat area, largest = 0;
	int flipped;

	[root layoutSubtreeIfNeeded];
	bounds = root.bounds;
	*ready = 1;
	for (NSView *view in root.subviews) {
		frame = view.frame;
		if (view.hidden || view.alphaValue <= 0 ||
		    NSIsEmptyRect(frame) || NSEqualRects(frame, bounds))
			continue;
		if (!NSContainsRect(bounds, frame)) {
			*ready = 0;
			continue;
		}
		area = NSWidth(frame) * NSHeight(frame);
		if (area > largest) {
			content = frame;
			largest = area;
		}
	}
	if (NSIsEmptyRect(content)) {
		content = bounds;
		*ready = 0;
	}
	flipped = root.isFlipped;
	return (struct PopupMargin){
	    flipped ? NSMinY(content) : NSHeight(bounds) - NSMaxY(content),
	    NSMinX(content),
	    flipped ? NSHeight(bounds) - NSMaxY(content) : NSMinY(content),
	    NSWidth(bounds) - NSMaxX(content)};
}
