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
		NSButton *button;
		Method method;
		IMP original;
		void *library;
		const char *(*call)(const char *, const char *);
		SEL selector = sel_registerName("updateLayerWithFrame:inView:");
		NSData *before[3];
		NSUInteger tracking[3];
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
			((void (*)(id, SEL, NSRect, id))objc_msgSend)(button.cell, selector, button.bounds, button);
			before[i] = pixels(button.layer);
			tracking[i] = button.trackingAreas.count;
		}
		library = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
		CHECK(library);
		call = dlsym(library, "mak4_buttons_call");
		CHECK(call);
		for (cycle = 0; cycle < 8; cycle++) {
			CHECK(!strncmp(call("set", argv[2]), "PASS:", 5));
			for (i = 0; i < 3; i++) {
				button = [window standardWindowButton:i];
				((void (*)(id, SEL, NSRect, id))objc_msgSend)(button.cell, selector, button.bounds, button);
				CHECK(![pixels(button.layer) isEqual:before[i]]);
			}
			CHECK(!strncmp(call("restore", ""), "PASS:", 5));
			CHECK(method_getImplementation(method) == original);
			for (i = 0; i < 3; i++) {
				button = [window standardWindowButton:i];
				((void (*)(id, SEL, NSRect, id))objc_msgSend)(button.cell, selector, button.bounds, button);
				CHECK(button.trackingAreas.count == tracking[i]);
				CHECK([pixels(button.layer) isEqual:before[i]]);
			}
		}
		[window close];
		puts("PASS: eight button cycles restore native pixels, method and tracking areas");
	}
	return 0;
}
