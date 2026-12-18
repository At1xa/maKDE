#define TEST_APPKIT
#include "helpers.h"
#import <IOSurface/IOSurface.h>
#import <QuartzCore/QuartzCore.h>
#include <mach/mach.h>
#include <math.h>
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
- (void)updateLayer
{
	self.layer.backgroundColor = NSColor.clearColor.CGColor;
}
- (void)cacheDisplayInRect:(NSRect)rect
          toBitmapImageRep:(NSBitmapImageRep *)rep
{
	CHECK(rep.pixelsWide == (NSInteger)(rect.size.width *
	                                    self.captureScale) &&
	      rep.pixelsHigh == (NSInteger)(rect.size.height *
	                                    self.captureScale));
	if (!self.captures)
		self.captures = [NSHashTable
		    hashTableWithOptions:
		        NSPointerFunctionsStrongMemory |
		        NSPointerFunctionsObjectPointerPersonality];
	[self.captures addObject:rep];
	if (self.failing)
		[NSException raise:@"FixtureFailure" format:@"cache display"];
	[super cacheDisplayInRect:rect toBitmapImageRep:rep];
}
@end

@interface BitmapChild : NSView
@property BOOL inverted, empty;
@property double alpha;
@end
@interface AppearanceIcon : NSView
@end
@implementation AppearanceIcon
- (void)drawRect:(NSRect)dirty
{
	NSString *name;

	(void)dirty;
	name = [self.effectiveAppearance
	    bestMatchFromAppearancesWithNames:@[
		    NSAppearanceNameAqua, NSAppearanceNameDarkAqua
	    ]];
	[[name isEqual:NSAppearanceNameDarkAqua] ? NSColor.whiteColor :
	                                           NSColor.blackColor setFill];
	NSRectFill(self.bounds);
}
@end

@implementation BitmapChild
- (BOOL)isFlipped { return self.inverted; }
- (void)drawRect:(NSRect)dirty
{
	(void)dirty;
	if (self.empty || self.alpha <= 0.0)
		return;
	[[NSColor.redColor colorWithAlphaComponent:self.alpha] setFill];
	NSRectFill(NSMakeRect(0, 0, 8, 4));
	[[NSColor.blueColor colorWithAlphaComponent:self.alpha] setFill];
	NSRectFill(NSMakeRect(0, 4, 8, 4));
}
@end

static void
check_appearance(void)
{
	struct MkdStatusCanvas canvas = { 0 };
	AppearanceIcon *view = [[AppearanceIcon alloc]
	    initWithFrame:NSMakeRect(0, 0, 12, 12)];
	int light;

	for (light = 0; light < 2; light++) {
		IOSurfaceRef s;
		const unsigned char *px;

		mkd_status_render_appearance(view, light, light, light);
		s = mkd_status_render_cached(&canvas, view, view, 12, 12, 1, 0,
		                             NULL);
		CHECK(s && !IOSurfaceLock(s, kIOSurfaceLockReadOnly, NULL));
		px = IOSurfaceGetBaseAddress(s);
		CHECK(px[3] == 255 && (light ? px[0] > 240 : px[0] < 15));
		CHECK(!IOSurfaceUnlock(s, kIOSurfaceLockReadOnly, NULL));
		CFRelease(s);
	}
	mkd_status_canvas_clear(&canvas);
}

static void
check_layer(void)
{
	struct MkdStatusCanvas canvas = { 0 };
	BitmapRoot *root =
		[[BitmapRoot alloc] initWithFrame:NSMakeRect(0, 0, 8, 8)];
	CALayer *layer = [CALayer layer];
	IOSurfaceRef s;
	const unsigned char *px;

	root.layer = layer;
	root.wantsLayer = YES;
	[root addSubview:[[NSView alloc] initWithFrame:NSZeroRect]];
	layer.frame = root.bounds;
	layer.backgroundColor = NSColor.redColor.CGColor;
	root.failing = YES;
	s = mkd_status_render_cached(&canvas, nil, root, 12, 12, 2, 0, NULL);
	CHECK(s && !canvas.bitmap && !root.captures &&
	      IOSurfaceLock(s, kIOSurfaceLockReadOnly, NULL) == KERN_SUCCESS);
	px = (const unsigned char *)IOSurfaceGetBaseAddress(s) +
	     12 * IOSurfaceGetBytesPerRow(s) + 12 * 4;
	CHECK(px[2] > 200 && px[3] == 255 &&
	      IOSurfaceUnlock(s, kIOSurfaceLockReadOnly, NULL) ==
	              KERN_SUCCESS);
	CFRelease(s);
	mkd_status_canvas_clear(&canvas);
}

/* Verify full pixel bounds across the entire 12x12*scale surface for a given
 * (flipped, scale, alpha) point: zero padding outside the centered 8x8 icon,
 * expected premultiplied red/blue channels inside each interior half. */
static void
verify_surface_bounds(IOSurfaceRef surface, int flipped, double scale,
                      double alpha)
{
	const unsigned char *bytes;
	size_t w, h, row, x, y;
	size_t pad = (size_t)llround(2.0 * scale);
	size_t mid = (size_t)llround(6.0 * scale);
	size_t lim = (size_t)llround(10.0 * scale);
	int want = (int)lround(alpha * 255.0);
	int tol = 8;

	CHECK(IOSurfaceLock(surface, kIOSurfaceLockReadOnly, NULL) ==
	      KERN_SUCCESS);
	bytes = IOSurfaceGetBaseAddress(surface);
	w = IOSurfaceGetWidth(surface);
	h = IOSurfaceGetHeight(surface);
	row = IOSurfaceGetBytesPerRow(surface);
	CHECK(w == (size_t)(12 * scale) && h == (size_t)(12 * scale));
	for (y = 0; y < h; y++) {
		for (x = 0; x < w; x++) {
			const unsigned char *p = bytes + y * row + x * 4;
			int outside = x < pad || x >= lim || y < pad ||
			              y >= lim;

			if (alpha <= 0.0 || outside) {
				CHECK(p[0] == 0 && p[1] == 0 && p[2] == 0 &&
				      p[3] == 0);
				continue;
			}
			/* Check strict interior of each 4pt half (1px margin
			 * for non-integer 1.5x resampling boundaries). */
			if (x >= pad + 1 && x + 1 < lim) {
				int in_top = y >= pad + 1 && y + 1 < mid;
				int in_bot = y >= mid + 1 && y + 1 < lim;
				int is_red = flipped ? in_bot : in_top;
				int is_blue = flipped ? in_top : in_bot;

				if (is_red) {
					CHECK(abs((int)p[3] - want) <= tol &&
					      abs((int)p[2] - want) <= tol &&
					      p[0] <= tol && p[1] <= tol);
				} else if (is_blue) {
					CHECK(abs((int)p[3] - want) <= tol &&
					      abs((int)p[0] - want) <= tol &&
					      p[2] <= tol && p[1] <= tol);
				}
			}
		}
	}
	CHECK(IOSurfaceUnlock(surface, kIOSurfaceLockReadOnly, NULL) ==
	      KERN_SUCCESS);
}

static void
check(int flipped, double scale)
{
	static const double alphas[] = { 1.0, 0.5, 0.25, 0.0 };
	struct MkdStatusCanvas canvas = { 0 };
	BitmapRoot *root =
		[[BitmapRoot alloc] initWithFrame:NSMakeRect(0, 0, 8, 8)];
	BitmapChild *child = [[BitmapChild alloc] initWithFrame:root.bounds];
	NSWindow *window = [[NSWindow alloc]
	    initWithContentRect:root.bounds
	              styleMask:NSWindowStyleMaskBorderless
	                backing:NSBackingStoreBuffered
	                  defer:YES];
	IOSurfaceRef surface = NULL, same;
	size_t ai;

	root.inverted = child.inverted = flipped;
	root.captureScale = scale;
	child.alpha = 1.0;
	[root addSubview:child];
	window.contentView = root;

	surface = mkd_status_render_cached(&canvas, root, root, 12, 12, scale,
	                                   0, NULL);
	CHECK(surface && window.windowNumber == -1);
	verify_surface_bounds(surface, flipped, scale, 1.0);

	same = mkd_status_render_cached(&canvas, root, root, 12, 12, scale, 0,
	                                surface);
	CHECK(same == surface && root.captures.count == 1);
	CFRelease(same);

	root.failing = YES;
	CHECK(!mkd_status_render_cached(&canvas, root, root, 12, 12, scale, 0,
	                                surface) &&
	      !canvas.drawing && !canvas.bitmap);
	root.failing = NO;
	same = mkd_status_render_cached(&canvas, root, root, 12, 12, scale, 0,
	                                surface);
	CHECK(same == surface);
	CFRelease(same);

	/* Sweep full alpha grid {0.5, 0.25, 0.0} on this (flipped, scale). */
	for (ai = 1; ai < TEST_LEN(alphas); ai++) {
		child.alpha = alphas[ai];
		child.empty = alphas[ai] <= 0.0;
		child.needsDisplay = YES;
		same = mkd_status_render_cached(&canvas, root, root, 12, 12,
		                                scale, 0, surface);
		CHECK(same && same != surface);
		CFRelease(surface);
		surface = same;
		verify_surface_bounds(surface, flipped, scale, alphas[ai]);
	}
	CFRelease(surface);

	[child removeFromSuperview];
	surface = mkd_status_render_cached(&canvas, root, root, 12, 12, scale,
	                                   0, NULL);
	CHECK(surface && !canvas.bitmap);
	CFRelease(surface);
	[root addSubview:child];
	surface = mkd_status_render_cached(&canvas, root, root, 12, 12, scale,
	                                   0, NULL);
	CHECK(surface && canvas.bitmap);
	CFRelease(surface);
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

static void
check_scene_applets(void)
{
	static const struct {
		const char *scene;
		const char *applet;
	} builtins[] = {
		{ "com.apple.menuextra.accessibility-shortcuts",
		  "accessibility" },
		{ "com.apple.menuextra.airdrop", "airdrop" },
		{ "com.apple.menuextra.audiovideo", "audiovideo" },
		{ "com.apple.menuextra.battery", "battery" },
		{ "com.apple.menuextra.bluetooth", "bluetooth" },
		{ "com.apple.menuextra.controlcenter", "controlcenter" },
		{ "com.apple.menuextra.display", "display" },
		{ "com.apple.menuextra.energy-mode", "energymode" },
		{ "com.apple.menuextra.faceTime", "facetime" },
		{ "com.apple.menuextra.focusmode", "focus" },
		{ "com.apple.menuextra.hearing", "hearing" },
		{ "com.apple.menuextra.keyboard", "keyboard" },
		{ "com.apple.menuextra.keyboard-brightness",
		  "keyboardbrightness" },
		{ "com.apple.menuextra.musicrecognition", "musicrecognition" },
		{ "com.apple.menuextra.now-playing", "nowplaying" },
		{ "com.apple.menuextra.screen-mirroring", "screenmirroring" },
		{ "com.apple.menuextra.sound", "sound" },
		{ "com.apple.menuextra.TimeMachine", "timemachine" },
		{ "com.apple.menuextra.timer", "timer" },
		{ "com.apple.menuextra.user", "userswitcher" },
		{ "com.apple.menuextra.voice-control", "voicecontrol" },
		{ "com.apple.menuextra.vpn", "vpn" },
		{ "com.apple.menuextra.wifi", "wifi" }
	};
	static const struct {
		const char *label;
		const char *applet;
	} chrono[] = {
		{ "Stage Manager", "stagemanager" },
		{ "Dark Mode", "darkmode" },
		{ "Night Shift", "nightshift" },
		{ "True Tone", "truetone" },
		{ "Capture Screen", "screenshot" },
		{ "Lock Screen", "lockscreen" },
		{ "Sleep", "sleep" },
		{ "Screen Saver", "screensaver" },
		{ "Shortcuts", "shortcuts" },
		{ "Edge Light", "ringlight" },
	};
	static const char *const builtin_non_applets[] = {
		"com.apple.menuextra.clock",
		"com.apple.menuextra.",
		"com.apple.menuextra.sound2",
		"com.apple.menuextra.battery/extra",
		"com.apple.menuextra.controlcenter-1234-ABCD"
	};
	static const char *const non_builtins[] = {
		NULL,
		"",
		"com.apple.menuextra",
		"com.apple.menuextra_sound",
		"xcom.apple.menuextra.sound",
		"COM.APPLE.MENUEXTRA.sound",
		"org.example.TrayItem",
		"battery",
		"sound",
		"nowplaying"
	};
	size_t i;

	for (i = 0; i < TEST_LEN(builtins); i++) {
		const char *got = mkd_status_scene_applet(builtins[i].scene);

		CHECK(mkd_status_scene_builtin(builtins[i].scene) == 1);
		CHECK(got != NULL && !strcmp(got, builtins[i].applet));
	}
	for (i = 0; i < TEST_LEN(chrono); i++) {
		const char *got = mkd_status_scene_applet_labeled(
			"com.apple.menuextra.controlcenter-1234-ABCD",
			chrono[i].label);

		CHECK(got != NULL && !strcmp(got, chrono[i].applet));
	}
	CHECK(mkd_status_scene_applet_labeled(
		      "com.apple.menuextra.controlcenter-1234-ABCD",
		      "Custom Third Party Control") == NULL);
	for (i = 0; i < TEST_LEN(builtin_non_applets); i++) {
		CHECK(mkd_status_scene_builtin(builtin_non_applets[i]) == 1);
		CHECK(mkd_status_scene_applet(builtin_non_applets[i]) == NULL);
	}
	for (i = 0; i < TEST_LEN(non_builtins); i++) {
		CHECK(mkd_status_scene_builtin(non_builtins[i]) == 0);
		CHECK(mkd_status_scene_applet(non_builtins[i]) == NULL);
	}
}

int
test_status_bitmap(void)
{
	@autoreleasepool {
		static const struct {
			int flipped;
			double scale;
		} cases[] = {
			{ 0, 1 },   { 1, 1 },   { 0, 2 },
			{ 1, 2 },   { 0, 1.5 }, { 1, 1.5 }
		};
		size_t i;

		for (i = 0; i < TEST_LEN(cases); i++)
			check(cases[i].flipped, cases[i].scale);
		check_layer();
		check_appearance();
		check_canvas_recycle();
		check_scene_applets();
	}
	puts("PASS: bitmap flipped/scale/alpha pixel bounds, canvas reuse, "
	     "appearance, exceptions and all 7 scene applets");
	return 0;
}
