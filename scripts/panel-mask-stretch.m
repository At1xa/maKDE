#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#import <Metal/Metal.h>
#include <stdio.h>

#include "../src/objc.h"
#include "../src/menubar/raster-stretch.h"
#include "../src/menubar/mask-image.h"

CGImageRef panel_raster_mask_side(const char *directory, unsigned south,
    double width, double height, double scale, unsigned borders);
CGImageRef panel_raster_stretch_side(const char *directory, unsigned south,
    double width, double height, double scale, unsigned borders);

static CALayer *
mask_layer(CALayer *layer)
{
	CALayer *child, *found;

	if (layer.mask)
		return layer.mask;
	for (child in layer.sublayers)
		if ((found = mask_layer(child)))
			return found;
	return nil;
}

static NSData *
capture(CALayer *layer, double width, double height, double scale)
{
	size_t w = width * scale, h = height * scale;
	NSMutableData *data = [NSMutableData dataWithLength:w * h * 4];
	id<MTLDevice> device = MTLCreateSystemDefaultDevice();
	id<MTLCommandQueue> queue = [device newCommandQueue];
	MTLTextureDescriptor *descriptor = [MTLTextureDescriptor
	    texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
	    width:w height:h mipmapped:NO];
	id<MTLTexture> texture;
	CARenderer *renderer;
	CALayer *root = [CALayer layer], *box = [CALayer layer];
	CALayer *copy = [CALayer layer], *white = [CALayer layer];
	id<MTLCommandBuffer> marker;

	descriptor.usage = MTLTextureUsageRenderTarget |
	    MTLTextureUsageShaderRead;
	descriptor.storageMode = MTLStorageModeShared;
	texture = [device newTextureWithDescriptor:descriptor];
	if (!texture)
		exit(1);
	renderer = [CARenderer rendererWithMTLTexture:texture options:
	    @{kCARendererMetalCommandQueue:queue}];
	root.frame = CGRectMake(0, 0, w, h);
	box.bounds = copy.frame = CGRectMake(0, 0, width, height);
	box.anchorPoint = CGPointZero;
	box.transform = CATransform3DMakeScale(scale, scale, 1);
	copy.contents = layer.contents;
	copy.contentsScale = scale;
	copy.contentsGravity = layer.contentsGravity;
	copy.contentsCenter = layer.contentsCenter;
	copy.contentsRect = layer.contentsRect;
	white.frame = copy.frame;
	white.backgroundColor = CGColorGetConstantColor(kCGColorWhite);
	white.mask = copy;
	[box addSublayer:white];
	[root addSublayer:box];
	renderer.layer = root;
	renderer.bounds = root.frame;
	[CATransaction flush];
	[renderer beginFrameAtTime:CACurrentMediaTime() timeStamp:NULL];
	[renderer addUpdateRect:renderer.bounds];
	[renderer render];
	[renderer endFrame];
	marker = [queue commandBuffer];
	[marker commit];
	[marker waitUntilCompleted];
	[texture getBytes:data.mutableBytes bytesPerRow:w * 4
	    fromRegion:MTLRegionMake2D(0, 0, w, h) mipmapLevel:0];
	return data;
}

static NSData *
present(NSWindow *window, NSVisualEffectView *effect, CGImageRef image,
    double width, double height, double scale, int compact)
{
	NSImage *mask;
	CALayer *layer;

	mask = compact ? mak4_panel_mask_image(image,
	    CGSizeMake(width, height), scale) :
	    [[NSImage alloc] initWithCGImage:image size:NSMakeSize(width, height)];
	[CATransaction begin];
	[CATransaction setDisableActions:YES];
	[window setContentSize:NSMakeSize(width, height)];
	effect.maskImage = mask;
	[window display];
	[effect layoutSubtreeIfNeeded];
	[CATransaction commit];
	[CATransaction flush];
	CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.001, false);
	layer = mask_layer(effect.layer);
	if (!layer) {
		fputs("missing actual visual-effect mask layer\n", stderr);
		exit(1);
	}
	return capture(layer, width, height, scale);
}

int
main(int argc, char **argv)
{
	@autoreleasepool {
		NSVisualEffectView *effect;
		NSWindow *window;
		unsigned side, borders, scale, step, height, cases = 0;
		size_t before = 0, after = 0;

		if (argc != 2)
			return 1;
		[NSApplication sharedApplication];
		window = [[NSWindow alloc] initWithContentRect:
		    NSMakeRect(0, 0, 1440, 48)
		    styleMask:NSWindowStyleMaskBorderless
		    backing:NSBackingStoreBuffered defer:NO];
		window.releasedWhenClosed = NO;
		effect = [[NSVisualEffectView alloc] initWithFrame:
		    NSMakeRect(0, 0, 1440, 48)];
		effect.wantsLayer = YES;
		effect.state = NSVisualEffectStateActive;
		effect.blendingMode = NSVisualEffectBlendingModeBehindWindow;
		window.contentView = effect;
		[window orderWindow:NSWindowBelow relativeTo:0];
		[window display];
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.1, false);
		printf("window backing scale=%g screen=%g\n",
		    window.backingScaleFactor, window.screen.backingScaleFactor);
		for (side = 0; side < 2; ++side)
		for (scale = 1; scale <= 2; ++scale)
		for (height = 24; height <= 48; height += 24)
		for (step = 0; step < 9; ++step)
		for (borders = 0; borders < 16; ++borders) {
			@autoreleasepool {
				double width = 1440 - 2 * step;
				CGImageRef full, compact;
				NSData *expected, *actual;

				full = panel_raster_mask_side(argv[1], side,
				    width, height, scale, borders);
				compact = panel_raster_stretch_side(argv[1], side,
				    width, height, scale, borders);
				if (!full || !compact)
					return 1;
				expected = present(window, effect, full, width,
				    height, scale, 0);
				if (((const unsigned char *)expected.bytes)[
				    ((size_t)(height * scale / 2) *
				    (size_t)(width * scale) +
				    (size_t)(width * scale / 2)) * 4 + 3] != 255) {
					fputs("reference mask center is not opaque\n",
					    stderr);
					[window close];
					return 1;
				}
				if (borders == 15) {
					const unsigned char *pixels = expected.bytes;
					size_t i;
					int transparent = 0;
					for (i = 3; i < expected.length; i += 4)
						transparent |= pixels[i] < 255;
					if (!transparent) {
						fputs("reference lost rounded corners\n",
						    stderr);
						[window close];
						return 1;
					}
				}
				actual = present(window, effect, compact, width,
				    height, scale, 1);
				if (![expected isEqual:actual]) {
					const unsigned char *a = expected.bytes;
					const unsigned char *b = actual.bytes;
					size_t i, differences = 0;
					for (i = 0; i < expected.length; ++i) {
						if (a[i] != b[i] && differences < 8)
							printf("diff offset=%zu %u/%u\n",
							    i, a[i], b[i]);
						differences += a[i] != b[i];
					}
					printf("bytes=%zu diff=%zu first=%u/%u "
					    "alpha=%u/%u mask=%d/%d decode=%p/%p\n",
					    expected.length, differences, a[0], b[0],
					    a[3], b[3], CGImageIsMask(full),
					    CGImageIsMask(compact), CGImageGetDecode(full),
					    CGImageGetDecode(compact));
					fprintf(stderr, "FAIL: side=%u scale=%u "
					    "height=%u step=%u borders=%u "
					    "width=%zu/%zu\n", side, scale,
					    height, step, borders,
					    CGImageGetWidth(full),
					    CGImageGetWidth(compact));
					[window close];
					return 1;
				}
				before += CGImageGetBytesPerRow(full) *
				    CGImageGetHeight(full);
				after += CGImageGetBytesPerRow(compact) *
				    CGImageGetHeight(compact);
				CGImageRelease(compact);
				CGImageRelease(full);
				++cases;
			}
		}
		[window close];
		printf("PASS: %u actual visual-effect mask comparisons; "
		    "raster bytes=%zu compact=%zu\n", cases, before, after);
	}
	return 0;
}
