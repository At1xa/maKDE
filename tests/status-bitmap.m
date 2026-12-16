#define TEST_APPKIT
#include "helpers.h"
#import <IOSurface/IOSurface.h>
#import <QuartzCore/QuartzCore.h>
#include <mach/mach.h>
#include "../src/menubar/status-pixels.h"
#include "../src/menubar/status-render.h"
#include "../src/menubar/status-windows.h"

@interface BitmapRoot : NSView
@property BOOL inverted, failing;
@property double captureScale;
@property(strong) NSHashTable *captures;
@end
@implementation BitmapRoot
- (BOOL)isFlipped { return self.inverted; }
- (BOOL)wantsUpdateLayer { return YES; }
- (void)updateLayer { self.layer.backgroundColor = NSColor.clearColor.CGColor; }
- (void)cacheDisplayInRect:(NSRect)rect toBitmapImageRep:(NSBitmapImageRep *)rep {
	CHECK(rep.pixelsWide == (NSInteger)(rect.size.width * self.captureScale) &&
	    rep.pixelsHigh == (NSInteger)(rect.size.height * self.captureScale));
	if (!self.captures)
		self.captures = [NSHashTable hashTableWithOptions:
		    NSPointerFunctionsStrongMemory | NSPointerFunctionsObjectPointerPersonality];
	[self.captures addObject:rep];
	if (self.failing) [NSException raise:@"FixtureFailure" format:@"cache display"];
	[super cacheDisplayInRect:rect toBitmapImageRep:rep];
}
@end

@interface BitmapChild : NSView
@property BOOL inverted, translucent, empty;
@end
@interface AppearanceIcon : NSView
@end
@implementation AppearanceIcon
- (void)drawRect:(NSRect)dirty {
	(void)dirty;
	NSString *name = [self.effectiveAppearance bestMatchFromAppearancesWithNames:
	    @[NSAppearanceNameAqua, NSAppearanceNameDarkAqua]];
	[[name isEqual:NSAppearanceNameDarkAqua] ? NSColor.whiteColor : NSColor.blackColor setFill];
	NSRectFill(self.bounds);
}
@end

@implementation BitmapChild
- (BOOL)isFlipped { return self.inverted; }
- (void)drawRect:(NSRect)dirty {
	(void)dirty;
	if (self.empty) return;
	[[NSColor.redColor colorWithAlphaComponent:self.translucent ? 0.5 : 1] setFill];
	NSRectFill(NSMakeRect(0, 0, 8, 4));
	[[NSColor.blueColor colorWithAlphaComponent:self.translucent ? 0.5 : 1] setFill];
	NSRectFill(NSMakeRect(0, 4, 8, 4));
}
@end

static void
check_appearance(void)
{
	struct MkdStatusCanvas canvas = {0};
	AppearanceIcon *view = [[AppearanceIcon alloc] initWithFrame:NSMakeRect(0, 0, 12, 12)];
	for (int light = 0; light < 2; light++) {
		mkd_status_render_appearance(view, light, light, light);
		IOSurfaceRef s = mkd_status_render_cached(&canvas, view, view, 12, 12, 1, 0, NULL);
		CHECK(s && !IOSurfaceLock(s, kIOSurfaceLockReadOnly, NULL));
		const unsigned char *px = IOSurfaceGetBaseAddress(s);
		CHECK(px[3] == 255 && (light ? px[0] > 240 : px[0] < 15));
		CHECK(!IOSurfaceUnlock(s, kIOSurfaceLockReadOnly, NULL));
		CFRelease(s);
	}
	mkd_status_canvas_clear(&canvas);
}

static void
check_layer(void)
{
	struct MkdStatusCanvas canvas = {0};
	BitmapRoot *root = [[BitmapRoot alloc] initWithFrame:NSMakeRect(0, 0, 8, 8)];
	CALayer *layer = [CALayer layer];
	root.layer = layer; root.wantsLayer = YES;
	[root addSubview:[[NSView alloc] initWithFrame:NSZeroRect]];
	layer.frame = root.bounds; layer.backgroundColor = NSColor.redColor.CGColor;
	root.failing = YES;
	IOSurfaceRef s = mkd_status_render_cached(&canvas, nil, root, 12, 12, 2, 0, NULL);
	CHECK(s && !canvas.bitmap && !root.captures &&
	    IOSurfaceLock(s, kIOSurfaceLockReadOnly, NULL) == KERN_SUCCESS);
	const unsigned char *px = (const unsigned char *)IOSurfaceGetBaseAddress(s) +
	    12 * IOSurfaceGetBytesPerRow(s) + 12 * 4;
	CHECK(px[2] > 200 && px[3] == 255 &&
	    IOSurfaceUnlock(s, kIOSurfaceLockReadOnly, NULL) == KERN_SUCCESS);
	CFRelease(s);
	mkd_status_canvas_clear(&canvas);
}

static void
check(int flipped, double scale)
{
	struct MkdStatusCanvas canvas = {0};
	BitmapRoot *root = [[BitmapRoot alloc] initWithFrame:NSMakeRect(0, 0, 8, 8)];
	BitmapChild *child = [[BitmapChild alloc] initWithFrame:root.bounds];
	NSWindow *window = [[NSWindow alloc] initWithContentRect:root.bounds
	    styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:YES];
	IOSurfaceRef surface, same;
	unsigned char *bytes;
	size_t row, red, blue, x, y;

	root.inverted = child.inverted = flipped;
	root.captureScale = scale;
	[root addSubview:child];
	window.contentView = root;
	surface = mkd_status_render_cached(&canvas, root, root, 12, 12, scale, 0, NULL);
	CHECK(surface && IOSurfaceGetWidth(surface) == (size_t)(12 * scale) &&
	    window.windowNumber == -1 && IOSurfaceLock(surface, kIOSurfaceLockReadOnly, NULL) == KERN_SUCCESS);
	bytes = IOSurfaceGetBaseAddress(surface);
	row = IOSurfaceGetBytesPerRow(surface);
	red = (size_t)((flipped ? 8 : 3) * scale) * row + (size_t)(4 * scale) * 4;
	blue = (size_t)((flipped ? 3 : 8) * scale) * row + (size_t)(4 * scale) * 4;
	CHECK(bytes[red + 2] > 200 && bytes[red] < 10 && bytes[blue] > 200 &&
	    bytes[blue + 2] < 10 && bytes[3] == 0);
	CHECK(IOSurfaceUnlock(surface, kIOSurfaceLockReadOnly, NULL) == KERN_SUCCESS);
	same = mkd_status_render_cached(&canvas, root, root, 12, 12, scale, 0, surface);
	CHECK(same == surface && root.captures.count == 1);
	CFRelease(same);
	root.failing = YES;
	CHECK(!mkd_status_render_cached(&canvas, root, root, 12, 12, scale, 0, surface) &&
	    !canvas.drawing && !canvas.bitmap);
	root.failing = NO;
	same = mkd_status_render_cached(&canvas, root, root, 12, 12, scale, 0, surface);
	CHECK(same == surface);
	CFRelease(same);
	child.translucent = YES; child.needsDisplay = YES;
	same = mkd_status_render_cached(&canvas, root, root, 12, 12, scale, 0, surface);
	CHECK(same && same != surface);
	CFRelease(surface); surface = same;
	CHECK(IOSurfaceLock(surface, kIOSurfaceLockReadOnly, NULL) == KERN_SUCCESS);
	bytes = IOSurfaceGetBaseAddress(surface);
	CHECK(bytes[red + 3] >= 126 && bytes[red + 3] <= 129 &&
	    bytes[red + 2] >= 126 && bytes[red + 2] <= 129);
	CHECK(IOSurfaceUnlock(surface, kIOSurfaceLockReadOnly, NULL) == KERN_SUCCESS);
	child.empty = YES; child.needsDisplay = YES;
	same = mkd_status_render_cached(&canvas, root, root, 12, 12, scale, 0, surface);
	CHECK(same && same != surface && IOSurfaceLock(same, kIOSurfaceLockReadOnly, NULL) == KERN_SUCCESS);
	bytes = IOSurfaceGetBaseAddress(same);
	for (y = 0; y < IOSurfaceGetHeight(same); y++)
		for (x = 0; x < IOSurfaceGetWidth(same); x++)
			CHECK(bytes[y * row + x * 4 + 3] == 0);
	CHECK(IOSurfaceUnlock(same, kIOSurfaceLockReadOnly, NULL) == KERN_SUCCESS);
	CFRelease(same); CFRelease(surface);
	[child removeFromSuperview];
	surface = mkd_status_render_cached(&canvas, root, root, 12, 12, scale, 0, NULL);
	CHECK(surface && !canvas.bitmap); CFRelease(surface);
	[root addSubview:child];
	surface = mkd_status_render_cached(&canvas, root, root, 12, 12, scale, 0, NULL);
	CHECK(surface && canvas.bitmap); CFRelease(surface);
	mkd_status_canvas_clear(&canvas);
}

static IOSurfaceRef
canvas_frame(struct MkdStatusCanvas *canvas, size_t width, double red,
             IOSurfaceRef current)
{
	CGContextRef context = mkd_status_canvas_begin(canvas, width, 8);

	CHECK(context);
	CGContextSetRGBFillColor(context, red, 0, 0, 1);
	CGContextFillRect(context, CGRectMake(0, 0, width, 8));
	return mkd_status_canvas_finish(canvas, current);
}

static unsigned
canvas_pixel(IOSurfaceRef surface)
{
	unsigned value;

	CHECK(IOSurfaceLock(surface, kIOSurfaceLockReadOnly, NULL) == 0);
	value = *(unsigned *)IOSurfaceGetBaseAddress(surface);
	CHECK(IOSurfaceUnlock(surface, kIOSurfaceLockReadOnly, NULL) == 0);
	return value;
}

static void
check_canvas_recycle(void)
{
	struct MkdStatusCanvas canvas = { 0 };
	IOSurfaceRef first, second, same, third, fourth, small;

	first = canvas_frame(&canvas, 16, 1, NULL);
	CHECK(first);
	same = canvas_frame(&canvas, 16, 1, first);
	CHECK(same == first);
	CFRelease(same);
	second = canvas_frame(&canvas, 16, .5, first);
	CHECK(second && second != first &&
	      canvas_pixel(first) != canvas_pixel(second));
	mkd_status_canvas_recycle(&canvas, first);
	third = canvas_frame(&canvas, 16, .25, second);
	CHECK(third == first && canvas_pixel(third) != canvas_pixel(second));
	small = canvas_frame(&canvas, 8, 1, NULL);
	CHECK(small);
	mkd_status_canvas_recycle(&canvas, small);
	fourth = canvas_frame(&canvas, 16, .75, third);
	CHECK(fourth && fourth != small && fourth != third &&
	      fourth != second && !canvas.spare);
	CFRelease(fourth);
	CFRelease(small);
	CFRelease(third);
	CFRelease(second);
	CFRelease(first);
	mkd_status_canvas_clear(&canvas);
}

int
main(void)
{
	@autoreleasepool {
		static const struct { int flipped; double scale; } cases[] = {
			{0, 1}, {1, 1}, {0, 2}, {1, 2}, {0, 1.5}, {1, 1.5}
		};
		[NSApplication sharedApplication];
		for (size_t i = 0; i < TEST_LEN(cases); i++)
			check(cases[i].flipped, cases[i].scale);
		check_layer();
		check_appearance();
		check_canvas_recycle();
		CHECK(mkd_status_scene_builtin("com.apple.menuextra.clock") &&
		    !mkd_status_scene_applet("com.apple.menuextra.clock") &&
		    !mkd_status_scene_builtin("org.example.TrayItem") &&
		    !strcmp(mkd_status_scene_applet("com.apple.menuextra.now-playing"), "nowplaying"));
	}
	puts("PASS: bitmap child capture, canvas reuse, orientation, transparency and exceptions");
	return 0;
}
