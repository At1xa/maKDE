#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { \
	fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); \
	return 1; } } while (0)

static NSData *
pixels(CALayer *layer)
{
	NSBitmapImageRep *bitmap;
	NSGraphicsContext *context;
	NSSize size = layer.bounds.size;

	bitmap = [[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL
	    pixelsWide:64 pixelsHigh:64 bitsPerSample:8 samplesPerPixel:4
	    hasAlpha:YES isPlanar:NO colorSpaceName:NSDeviceRGBColorSpace
	    bytesPerRow:256 bitsPerPixel:32];
	context = [NSGraphicsContext graphicsContextWithBitmapImageRep:bitmap];
	CGContextScaleCTM(context.CGContext, 64 / size.width, 64 / size.height);
	[layer renderInContext:context.CGContext];
	return [NSData dataWithBytes:bitmap.bitmapData length:64 * 256];
}

static int
mapped(const char *path)
{
	uint32_t i;

	for (i = 0; i < _dyld_image_count(); i++)
		if (!strcmp(_dyld_get_image_name(i), path))
			return 1;
	return 0;
}

static void
drain(void)
{
	NSDate *until = [NSDate dateWithTimeIntervalSinceNow:1.3];

	while (until.timeIntervalSinceNow > 0)
		[NSRunLoop.mainRunLoop runMode:NSDefaultRunLoopMode
		    beforeDate:[NSDate dateWithTimeIntervalSinceNow:.01]];
}

int
main(int argc, char **argv)
{
	@autoreleasepool {
		NSWindow *window;
		NSWindow *late;
		NSButton *button;
		Method method, vp_layout = NULL;
		IMP original, vp_original = NULL;
		void *library;
		const char *(*call)(const char *, const char *);
		SEL selector = sel_registerName("updateLayerWithFrame:inView:");
		NSData *before[3];
		NSUInteger tracking[3], subviews[3];
		SEL actions[3];
		id targets[3];
		NSRect frames[3];
		unsigned cycle, i;

		CHECK(argc == 3);
		[NSApplication sharedApplication];
		[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
		window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 300, 200)
		    styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
		    NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable
		    backing:NSBackingStoreBuffered defer:NO];
		window.releasedWhenClosed = NO;
		[window layoutIfNeeded];
		[window displayIfNeeded];
		method = class_getInstanceMethod(objc_getClass("_NSThemeWidgetCell"), selector);
		CHECK(method);
		original = method_getImplementation(method);
		if (objc_getClass("NSThemeWidgetAquaduckVisualProvider")) {
			vp_layout = class_getInstanceMethod(
			    objc_getClass("NSThemeWidgetAquaduckVisualProvider"),
			    sel_registerName("layout"));
			CHECK(vp_layout);
			vp_original = method_getImplementation(vp_layout);
		}
		for (i = 0; i < 3; i++) {
			button = [window standardWindowButton:i];
			button.wantsLayer = YES;
			CHECK(button && button.layer);
			[button layoutSubtreeIfNeeded];
			[button updateLayer];
			before[i] = pixels(button.layer);
			tracking[i] = button.trackingAreas.count;
			subviews[i] = button.subviews.count;
			actions[i] = button.action;
			targets[i] = button.target;
			frames[i] = button.frame;
		}
		library = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
		CHECK(library);
		call = dlsym(library, "mak4_buttons_call");
		CHECK(call);
		for (cycle = 0; cycle < 8; cycle++) {
			CHECK(!strncmp(call("set", argv[2]), "PASS:", 5));
			for (i = 0; i < 3; i++) {
				id oxygen;

				button = [window standardWindowButton:i];
				[button layoutSubtreeIfNeeded];
				[button updateLayer];
				CHECK(button.subviews.count == 0);
				CHECK(![pixels(button.layer) isEqual:before[i]]);
				CHECK(button.action == actions[i] && button.target == targets[i]);
				CHECK(NSEqualRects(button.frame, frames[i]) && !button.hidden);
				CHECK(button.trackingAreas.count == tracking[i] + 1);
				/* Compatibility renderers still use the cell entry point. */
				oxygen = button.layer.contents;
				button.layer.contents = nil;
				((void (*)(id, SEL, NSRect, id))objc_msgSend)(button.cell,
				    selector, button.bounds, button);
				CHECK(button.layer.contents == oxygen);
			}
			CHECK([window standardWindowButton:0].layer.contents !=
			    [window standardWindowButton:1].layer.contents);
			CHECK([window standardWindowButton:1].layer.contents !=
			    [window standardWindowButton:2].layer.contents);
			late = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 300, 200)
			    styleMask:window.styleMask backing:NSBackingStoreBuffered defer:NO];
			late.releasedWhenClosed = NO;
			[late layoutIfNeeded];
			for (i = 0; i < 3; i++) {
				button = [late standardWindowButton:i];
				[button layoutSubtreeIfNeeded];
				[button updateLayer];
				CHECK(button.subviews.count == 0);
				CHECK(button.layer.contents == [window standardWindowButton:i].layer.contents);
			}
			CHECK(!strncmp(call("restore", ""), "PASS:", 5));
			CHECK(method_getImplementation(method) == original);
			if (vp_layout)
				CHECK(method_getImplementation(vp_layout) == vp_original);
			[window layoutIfNeeded];
			[window displayIfNeeded];
			[late layoutIfNeeded];
			[late displayIfNeeded];
			for (i = 0; i < 3; i++) {
				button = [window standardWindowButton:i];
				[button layoutSubtreeIfNeeded];
				[button updateLayer];
				CHECK(button.trackingAreas.count == tracking[i]);
				CHECK(button.subviews.count == subviews[i]);
				CHECK([pixels(button.layer) isEqual:before[i]]);
				button = [late standardWindowButton:i];
				[button layoutSubtreeIfNeeded];
				[button updateLayer];
				CHECK(button.trackingAreas.count == tracking[i]);
				CHECK(button.subviews.count == subviews[i]);
				CHECK([pixels(button.layer) isEqual:before[i]]);
			}
			[late close];
		}
		CHECK(dlclose(library) == 0);
		drain();
		CHECK(!mapped(argv[1]));
		for (cycle = 0; cycle < 4; cycle++) {
			library = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
			CHECK(library);
			call = dlsym(library, "mak4_buttons_call");
			CHECK(call);
			CHECK(!strncmp(call("set", argv[2]), "PASS:", 5));
			for (i = 0; i < 3; i++) {
				button = [window standardWindowButton:i];
				[button layoutSubtreeIfNeeded];
				[button updateLayer];
				CHECK(button.layer.contents && button.subviews.count == 0);
				CHECK(button.trackingAreas.count == tracking[i] + 1);
			}
			CHECK(!strncmp(call("restore", ""), "PASS:", 5));
			CHECK(dlclose(library) == 0);
			drain();
			CHECK(!mapped(argv[1]));
		}
		[window close];
		puts("PASS: eight update cycles and four image reloads preserve native actions, frames, pixels and tracking areas; both render paths replace button contents");
	}
	return 0;
}
