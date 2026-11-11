#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#include <dlfcn.h>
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

int
main(int argc, char **argv)
{
	@autoreleasepool {
		NSWindow *window;
		NSWindow *late;
		NSButton *button;
		Method method;
		IMP original;
		void *library;
		const char *(*call)(const char *, const char *);
		SEL selector = sel_registerName("updateLayerWithFrame:inView:");
		NSData *before[3];
		NSUInteger tracking[3];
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
		method = class_getInstanceMethod(objc_getClass("_NSThemeWidgetCell"), selector);
		CHECK(method);
		original = method_getImplementation(method);
		for (i = 0; i < 3; i++) {
			button = [window standardWindowButton:i];
			button.wantsLayer = YES;
			CHECK(button && button.layer);
			[button updateLayer];
			before[i] = pixels(button.layer);
			tracking[i] = button.trackingAreas.count;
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
				button = [window standardWindowButton:i];
				[button updateLayer];
				CHECK(![pixels(button.layer) isEqual:before[i]]);
				CHECK(button.action == actions[i] && button.target == targets[i]);
				CHECK(NSEqualRects(button.frame, frames[i]) && !button.hidden);
				CHECK(button.trackingAreas.count == tracking[i] + 1);
			}
			late = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 300, 200)
			    styleMask:window.styleMask backing:NSBackingStoreBuffered defer:NO];
			late.releasedWhenClosed = NO;
			for (i = 0; i < 3; i++) {
				button = [late standardWindowButton:i];
				button.wantsLayer = YES;
				[button updateLayer];
				CHECK(button.layer.contents == [window standardWindowButton:i].layer.contents);
			}
			CHECK(!strncmp(call("restore", ""), "PASS:", 5));
			CHECK(method_getImplementation(method) == original);
			for (i = 0; i < 3; i++) {
				button = [window standardWindowButton:i];
				[button updateLayer];
				CHECK(button.trackingAreas.count == tracking[i]);
				CHECK([pixels(button.layer) isEqual:before[i]]);
				button = [late standardWindowButton:i];
				[button updateLayer];
				CHECK(button.trackingAreas.count == tracking[i]);
				CHECK([pixels(button.layer) isEqual:before[i]]);
			}
			[late close];
		}
		[window close];
		puts("PASS: eight AppKit update cycles preserve actions and frames, restore native pixels, method and tracking areas");
	}
	return 0;
}
