#import <AppKit/AppKit.h>
#import <IOSurface/IOSurface.h>
#include <stdio.h>
#include <stdlib.h>

#include "../src/menubar/status-pixels.h"
#include "../src/menubar/status-canvas.h"
#include "../src/menubar/status-view.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); \
    exit(1); \
} } while (0)

@interface BitmapRoot : NSView
@property BOOL inverted, failing;
@property double captureScale;
@end
@implementation BitmapRoot
- (BOOL)isFlipped { return self.inverted; }
- (BOOL)wantsUpdateLayer { return YES; }
- (void)updateLayer { self.layer.backgroundColor = NSColor.clearColor.CGColor; }
- (void)cacheDisplayInRect:(NSRect)rect toBitmapImageRep:(NSBitmapImageRep *)rep
{
	CHECK(rep.pixelsWide == (NSInteger)(rect.size.width * self.captureScale));
	CHECK(rep.pixelsHigh == (NSInteger)(rect.size.height * self.captureScale));
	if (self.failing)
		[NSException raise:@"FixtureFailure" format:@"cache display"];
	[super cacheDisplayInRect:rect toBitmapImageRep:rep];
}
@end

@interface BitmapChild : NSView
@property BOOL inverted;
@end
@implementation BitmapChild
- (BOOL)isFlipped { return self.inverted; }
- (void)drawRect:(NSRect)dirty
{
	(void)dirty;
	[NSColor.redColor setFill];
	NSRectFill(NSMakeRect(0, 0, 8, 4));
	[NSColor.blueColor setFill];
	NSRectFill(NSMakeRect(0, 4, 8, 4));
}
@end

static void
check(int flipped, int scale)
{
	struct Mak4StatusCanvas canvas = {0};
	BitmapRoot *root;
	BitmapChild *child;
	NSWindow *window;
	IOSurfaceRef surface, same;
	unsigned char *bytes;
	size_t row, red, blue;

	root = [[BitmapRoot alloc] initWithFrame:NSMakeRect(0, 0, 8, 8)];
	root.inverted = flipped;
	root.captureScale = scale;
	child = [[BitmapChild alloc] initWithFrame:root.bounds];
	child.inverted = flipped;
	[root addSubview:child];
	window = [[NSWindow alloc] initWithContentRect:root.bounds
	    styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered
	    defer:YES];
	window.contentView = root;
	surface = mak4_status_render_cached(&canvas, root, root, 12, 12, scale, 0, NULL);
	CHECK(surface && IOSurfaceGetWidth(surface) == (size_t)(12 * scale));
	CHECK(window.windowNumber == -1);
	CHECK(IOSurfaceLock(surface, kIOSurfaceLockReadOnly, NULL) == KERN_SUCCESS);
	bytes = IOSurfaceGetBaseAddress(surface);
	row = IOSurfaceGetBytesPerRow(surface);
	red = (flipped ? 8 : 3) * scale * row + 4 * scale * 4;
	blue = (flipped ? 3 : 8) * scale * row + 4 * scale * 4;
	CHECK(bytes[red + 2] > 200 && bytes[red] < 10);
	CHECK(bytes[blue] > 200 && bytes[blue + 2] < 10);
	CHECK(bytes[3] == 0);
	CHECK(IOSurfaceUnlock(surface, kIOSurfaceLockReadOnly, NULL) == KERN_SUCCESS);
	same = mak4_status_render_cached(&canvas, root, root, 12, 12, scale, 0, surface);
	CHECK(same == surface);
	CFRelease(same);
	root.failing = YES;
	CHECK(!mak4_status_render_cached(&canvas, root, root, 12, 12, scale, 0, surface));
	CHECK(!canvas.drawing);
	root.failing = NO;
	same = mak4_status_render_cached(&canvas, root, root, 12, 12, scale, 0, surface);
	CHECK(same == surface);
	CFRelease(same);
	CFRelease(surface);
	mak4_status_canvas_clear(&canvas);
}

int
main(void)
{
	@autoreleasepool {
		[NSApplication sharedApplication];
		check(0, 1);
		check(1, 1);
		check(0, 2);
		check(1, 2);
	}
	puts("PASS: bitmap child capture, orientation, transparency "
	    "and exceptions");
	return 0;
}
