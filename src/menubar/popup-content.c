#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <objc/message.h>
#include <objc/runtime.h>

#include "../objc.h"
#include "popup-place.h"
#include "popup-content.h"

/* NSIsEmptyRect: a zero or negative side. */
static int
empty(CGRect r)
{
	return r.size.width <= 0 || r.size.height <= 0;
}

struct PopupMargin
mak4_popup_content(id window, int *ready)
{
	id root = MSG(id, window, "contentView"), subviews, view;
	CGRect bounds, content = CGRectZero, frame;
	CGFloat area, largest = 0;
	unsigned long i, n;
	int flipped;

	MSG(void, root, "layoutSubtreeIfNeeded");
	bounds = MSG(CGRect, root, "bounds");
	*ready = 1;
	subviews = MSG(id, root, "subviews");
	n = MSG(unsigned long, subviews, "count");
	for (i = 0; i < n; i++) {
		view = MSG1(id, subviews, "objectAtIndex:", unsigned long, i);
		frame = MSG(CGRect, view, "frame");
		if (MSG(BOOL, view, "isHidden") ||
		    MSG(CGFloat, view, "alphaValue") <= 0 ||
		    empty(frame) || CGRectEqualToRect(frame, bounds))
			continue;
		if (!CGRectContainsRect(bounds, frame)) {
			*ready = 0;
			continue;
		}
		area = frame.size.width * frame.size.height;
		if (area > largest) {
			content = frame;
			largest = area;
		}
	}
	if (empty(content)) {
		content = bounds;
		*ready = 0;
	}
	flipped = MSG(BOOL, root, "isFlipped");
	return (struct PopupMargin){
	    flipped ? CGRectGetMinY(content) :
	        bounds.size.height - CGRectGetMaxY(content),
	    CGRectGetMinX(content),
	    flipped ? bounds.size.height - CGRectGetMaxY(content) :
	        CGRectGetMinY(content),
	    bounds.size.width - CGRectGetMaxX(content)};
}
