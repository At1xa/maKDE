#import <AppKit/AppKit.h>
#import <IOSurface/IOSurface.h>
#import <QuartzCore/QuartzCore.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/menubar/status-pixels.h"
#include "../src/menubar/status-canvas.h"
#include "../src/menubar/status-view.h"
#include "../src/menubar/status-scene.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); \
    exit(1); \
} } while (0)

@interface BitmapRoot : NSView
@property BOOL inverted, failing;
@property double captureScale;
@property(strong) NSHashTable *captures;
@end
@implementation BitmapRoot
- (BOOL)isFlipped { return self.inverted; }
- (BOOL)wantsUpdateLayer { return YES; }
- (void)updateLayer { self.layer.backgroundColor = NSColor.clearColor.CGColor; }
- (void)cacheDisplayInRect:(NSRect)rect toBitmapImageRep:(NSBitmapImageRep *)rep
{
	CHECK(rep.pixelsWide == (NSInteger)(rect.size.width * self.captureScale));
	CHECK(rep.pixelsHigh == (NSInteger)(rect.size.height * self.captureScale));
	if (!self.captures)
		self.captures = [NSHashTable hashTableWithOptions:
		    NSPointerFunctionsStrongMemory | NSPointerFunctionsObjectPointerPersonality];
	[self.captures addObject:rep];
	if (self.failing)
		[NSException raise:@"FixtureFailure" format:@"cache display"];
	[super cacheDisplayInRect:rect toBitmapImageRep:rep];
}
@end

@interface BitmapChild : NSView
@property BOOL inverted, translucent, empty;
@end
@interface AppearanceIcon : NSView
@end
@implementation AppearanceIcon
- (void)drawRect:(NSRect)dirty
{
	(void)dirty;
	NSString *name = [self.effectiveAppearance bestMatchFromAppearancesWithNames:
	    @[NSAppearanceNameAqua, NSAppearanceNameDarkAqua]];
	NSColor *color = [name isEqual:NSAppearanceNameDarkAqua] ?
	    NSColor.whiteColor : NSColor.blackColor;
	[color setFill];
	NSRectFill(self.bounds);
}
@end

@implementation BitmapChild
- (BOOL)isFlipped { return self.inverted; }
- (void)drawRect:(NSRect)dirty
{
	(void)dirty;
	if (self.empty)
		return;
	[[NSColor.redColor colorWithAlphaComponent:
	    self.translucent ? 0.5 : 1] setFill];
	NSRectFill(NSMakeRect(0, 0, 8, 4));
	[[NSColor.blueColor colorWithAlphaComponent:
	    self.translucent ? 0.5 : 1] setFill];
	NSRectFill(NSMakeRect(0, 4, 8, 4));
}
@end

static void
check_appearance(void)
{
	struct Mak4StatusCanvas canvas = {0};
	AppearanceIcon *view = [[AppearanceIcon alloc]
	    initWithFrame:NSMakeRect(0, 0, 12, 12)];
	IOSurfaceRef surface;
	const unsigned char *pixels;
	int light;

	for (light = 0; light < 2; light++) {
		mak4_status_render_appearance(view, light, light, light);
		surface = mak4_status_render_cached(&canvas, view, view,
		    12, 12, 1, 0, NULL);
		CHECK(surface);
		CHECK(!IOSurfaceLock(surface, kIOSurfaceLockReadOnly, NULL));
		pixels = IOSurfaceGetBaseAddress(surface);
		CHECK(pixels[3] == 255);
		CHECK(light ? pixels[0] > 240 : pixels[0] < 15);
		CHECK(!IOSurfaceUnlock(surface, kIOSurfaceLockReadOnly, NULL));
		CFRelease(surface);
	}
	mak4_status_canvas_clear(&canvas);
}

static void
check_layer(void)
{
	struct Mak4StatusCanvas canvas = {0};
	BitmapRoot *root = [[BitmapRoot alloc] initWithFrame:NSMakeRect(0, 0,
	    8, 8)];
	IOSurfaceRef surface;
	const unsigned char *pixel;
	CALayer *layer = [CALayer layer];

	root.layer = layer;
	root.wantsLayer = YES;
	[root addSubview:[[NSView alloc] initWithFrame:NSZeroRect]];
	layer.frame = root.bounds;
	layer.backgroundColor = NSColor.redColor.CGColor;
	root.failing = YES;
	surface = mak4_status_render_cached(&canvas, nil, root, 12, 12, 2,
	    0, NULL);
	CHECK(surface && !canvas.bitmap && !root.captures);
	CHECK(IOSurfaceLock(surface, kIOSurfaceLockReadOnly, NULL) == KERN_SUCCESS);
	pixel = (const unsigned char *)IOSurfaceGetBaseAddress(surface) +
	    12 * IOSurfaceGetBytesPerRow(surface) + 12 * 4;
	CHECK(pixel[2] > 200 && pixel[3] == 255);
	CHECK(IOSurfaceUnlock(surface, kIOSurfaceLockReadOnly, NULL) ==
	    KERN_SUCCESS);
	CFRelease(surface);
	mak4_status_canvas_clear(&canvas);
}

static void
check(int flipped, double scale)
{
	struct Mak4StatusCanvas canvas = {0};
	BitmapRoot *root;
	BitmapChild *child;
	NSWindow *window;
	IOSurfaceRef surface, same;
	unsigned char *bytes;
	size_t row, red, blue, x, y;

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
	red = (size_t)((flipped ? 8 : 3) * scale) * row +
	    (size_t)(4 * scale) * 4;
	blue = (size_t)((flipped ? 3 : 8) * scale) * row +
	    (size_t)(4 * scale) * 4;
	CHECK(bytes[red + 2] > 200 && bytes[red] < 10);
	CHECK(bytes[blue] > 200 && bytes[blue + 2] < 10);
	CHECK(bytes[3] == 0);
	CHECK(IOSurfaceUnlock(surface, kIOSurfaceLockReadOnly, NULL) == KERN_SUCCESS);
	same = mak4_status_render_cached(&canvas, root, root, 12, 12, scale, 0, surface);
	CHECK(same == surface);
	CHECK(root.captures.count == 1);
	CFRelease(same);
	root.failing = YES;
	CHECK(!mak4_status_render_cached(&canvas, root, root, 12, 12, scale, 0, surface));
	CHECK(!canvas.drawing);
	CHECK(!canvas.bitmap);
	root.failing = NO;
	same = mak4_status_render_cached(&canvas, root, root, 12, 12, scale, 0, surface);
	CHECK(same == surface);
	CFRelease(same);
	child.translucent = YES;
	child.needsDisplay = YES;
	same = mak4_status_render_cached(&canvas, root, root, 12, 12, scale, 0, surface);
	CHECK(same && same != surface);
	CFRelease(surface);
	surface = same;
	CHECK(IOSurfaceLock(surface, kIOSurfaceLockReadOnly, NULL) == KERN_SUCCESS);
	bytes = IOSurfaceGetBaseAddress(surface);
	CHECK(bytes[red + 3] >= 126 && bytes[red + 3] <= 129);
	CHECK(bytes[red + 2] >= 126 && bytes[red + 2] <= 129);
	CHECK(IOSurfaceUnlock(surface, kIOSurfaceLockReadOnly, NULL) == KERN_SUCCESS);
	child.empty = YES;
	child.needsDisplay = YES;
	same = mak4_status_render_cached(&canvas, root, root, 12, 12, scale, 0, surface);
	CHECK(same && same != surface);
	CHECK(IOSurfaceLock(same, kIOSurfaceLockReadOnly, NULL) == KERN_SUCCESS);
	bytes = IOSurfaceGetBaseAddress(same);
	for (y = 0; y < IOSurfaceGetHeight(same); y++)
		for (x = 0; x < IOSurfaceGetWidth(same); x++)
			CHECK(bytes[y * row + x * 4 + 3] == 0);
	CHECK(IOSurfaceUnlock(same, kIOSurfaceLockReadOnly, NULL) == KERN_SUCCESS);
	CFRelease(same);
	CFRelease(surface);
	[child removeFromSuperview];
	surface = mak4_status_render_cached(&canvas, root, root, 12, 12,
	    scale, 0, NULL);
	CHECK(surface && !canvas.bitmap);
	CFRelease(surface);
	[root addSubview:child];
	surface = mak4_status_render_cached(&canvas, root, root, 12, 12,
	    scale, 0, NULL);
	CHECK(surface && canvas.bitmap);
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
		check(0, 1.5);
		check(1, 1.5);
		check_layer();
		check_appearance();
		CHECK(mak4_status_scene_builtin("com.apple.menuextra.clock"));
		CHECK(!mak4_status_scene_applet("com.apple.menuextra.clock"));
		CHECK(!mak4_status_scene_builtin("org.example.TrayItem"));
		CHECK(!strcmp(mak4_status_scene_applet("com.apple.menuextra.now-playing"),
		    "nowplaying"));
	}
	puts("PASS: bitmap child capture, orientation, transparency "
	    "and exceptions");
	return 0;
}
