#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#include <stdio.h>
#include <stdlib.h>

#include "../src/menubar/status-view.h"

@interface RenderView : NSView
@property BOOL reversed;
@end

@implementation RenderView
- (BOOL)isFlipped
{
	return self.reversed;
}
- (void)drawRect:(NSRect)dirty
{
	(void)dirty;
	[NSColor.redColor setFill];
	NSRectFill(NSMakeRect(0, self.reversed ? 0 : 4, 8, 4));
	[NSColor.blueColor setFill];
	NSRectFill(NSMakeRect(0, self.reversed ? 4 : 0, 8, 4));
}
@end

@interface RenderLayerView : RenderView
@end
@implementation RenderLayerView
- (BOOL)wantsUpdateLayer
{
	return YES;
}
- (void)updateLayer
{
	CALayer *top = [CALayer layer], *bottom = [CALayer layer];

	top.backgroundColor = NSColor.redColor.CGColor;
	bottom.backgroundColor = NSColor.blueColor.CGColor;
	top.frame = NSMakeRect(0, self.reversed ? 0 : 4, 8, 4);
	bottom.frame = NSMakeRect(0, self.reversed ? 4 : 0, 8, 4);
	self.layer.sublayers = @[top, bottom];
}
@end

static int
checkview(int layered, int flipped, int scale)
{
	Class type = layered ? RenderLayerView.class : RenderView.class;
	RenderView *view;
	IOSurfaceRef frame;
	const unsigned char *bytes, *top, *bottom;
	size_t stride;
	int valid;

	view = [[type alloc] initWithFrame:NSMakeRect(0, 0, 8, 8)];
	view.reversed = flipped;
	frame = mak4_status_render_prepared(view, view, 12, 16, scale, 0);
	if (!frame)
		return 0;
	IOSurfaceLock(frame, kIOSurfaceLockReadOnly, NULL);
	bytes = IOSurfaceGetBaseAddress(frame);
	stride = IOSurfaceGetBytesPerRow(frame);
	top = bytes + 5 * scale * stride + 3 * scale * 4;
	bottom = bytes + 10 * scale * stride + 3 * scale * 4;
	valid = top[2] == 255 && !top[0] && bottom[0] == 255 &&
	    !bottom[2] && !bytes[3];
	if (!valid)
		fprintf(stderr, "layered=%d flipped=%d scale=%d "
		    "top=%u/%u bottom=%u/%u\n", layered, flipped, scale,
		    top[2], top[0], bottom[2], bottom[0]);
	IOSurfaceUnlock(frame, kIOSurfaceLockReadOnly, NULL);
	CFRelease(frame);
	return valid;
}

int
main(void)
{
	@autoreleasepool {
		int layered, flipped, scale;

		[NSApplication sharedApplication];
		[NSApp setActivationPolicy:
		    NSApplicationActivationPolicyProhibited];
		for (layered = 0; layered < 2; layered++)
			for (flipped = 0; flipped < 2; flipped++)
				for (scale = 1; scale <= 2; scale++)
					if (!checkview(layered, flipped,
					    scale))
						return 1;
	}
	puts("PASS: generic tray artwork is upright and centred");
	return 0;
}
