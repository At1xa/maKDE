#define TEST_APPKIT
#include "../tests/helpers.h"
#include "probe-helpers.h"
#import <QuartzCore/QuartzCore.h>
#include <dlfcn.h>

static NSData *pixels(CALayer *layer) {
	NSSize size = layer.bounds.size;
	NSBitmapImageRep *bitmap = [[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL
	    pixelsWide:64 pixelsHigh:64 bitsPerSample:8 samplesPerPixel:4
	    hasAlpha:YES isPlanar:NO colorSpaceName:NSDeviceRGBColorSpace bytesPerRow:256 bitsPerPixel:32];
	NSGraphicsContext *context = [NSGraphicsContext graphicsContextWithBitmapImageRep:bitmap];
	CGContextScaleCTM(context.CGContext, 64 / size.width, 64 / size.height);
	[layer renderInContext:context.CGContext];
	return [NSData dataWithBytes:bitmap.bitmapData length:64 * 256];
}

static void check_restored(NSWindow *w, NSData *const before[3], const NSUInteger tracking[3], const NSUInteger subviews[3]) {
	[w layoutIfNeeded]; [w displayIfNeeded];
	for (unsigned i = 0; i < 3; i++) {
		NSButton *b = [w standardWindowButton:i];
		[b layoutSubtreeIfNeeded]; [b updateLayer];
		CHECK(b.trackingAreas.count == tracking[i] && b.subviews.count == subviews[i] && [pixels(b.layer) isEqual:before[i]]);
	}
}

int main(int argc, char **argv) {
	@autoreleasepool {
		NSWindow *window, *late;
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
		test_app_init(0);
		window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 300, 200)
		    styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
		    NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable
		    backing:NSBackingStoreBuffered defer:NO];
		window.releasedWhenClosed = NO;
		[window layoutIfNeeded]; [window displayIfNeeded];
		method = class_getInstanceMethod(objc_getClass("_NSThemeWidgetCell"), selector);
		CHECK(method);
		original = method_getImplementation(method);
		if (objc_getClass("NSThemeWidgetAquaduckVisualProvider")) {
			vp_layout = class_getInstanceMethod(objc_getClass("NSThemeWidgetAquaduckVisualProvider"), sel_registerName("layout"));
			CHECK(vp_layout);
			vp_original = method_getImplementation(vp_layout);
		}
		for (i = 0; i < 3; i++) {
			button = [window standardWindowButton:i]; button.wantsLayer = YES;
			CHECK(button && button.layer);
			[button layoutSubtreeIfNeeded]; [button updateLayer];
			before[i] = pixels(button.layer);
			tracking[i] = button.trackingAreas.count; subviews[i] = button.subviews.count;
			actions[i] = button.action; targets[i] = button.target; frames[i] = button.frame;
		}
		library = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL); CHECK(library);
		call = dlsym(library, "mak4_buttons_call"); CHECK(call);
		for (cycle = 0; cycle < 8; cycle++) {
			CHECK(!strncmp(call("set", argv[2]), "PASS:", 5));
			for (i = 0; i < 3; i++) {
				button = [window standardWindowButton:i];
				[button layoutSubtreeIfNeeded]; [button updateLayer];
				CHECK(button.subviews.count == 0 && ![pixels(button.layer) isEqual:before[i]] &&
				    button.action == actions[i] && button.target == targets[i] &&
				    NSEqualRects(button.frame, frames[i]) && !button.hidden &&
				    button.trackingAreas.count == tracking[i] + 1);
				id styled = button.layer.contents;
				button.layer.contents = nil;
				((void (*)(id, SEL, NSRect, id))objc_msgSend)(button.cell, selector, button.bounds, button);
				CHECK(button.layer.contents == styled);
			}
			CHECK([window standardWindowButton:0].layer.contents != [window standardWindowButton:1].layer.contents &&
			    [window standardWindowButton:1].layer.contents != [window standardWindowButton:2].layer.contents);
			late = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 300, 200)
			    styleMask:window.styleMask backing:NSBackingStoreBuffered defer:NO];
			late.releasedWhenClosed = NO; [late layoutIfNeeded];
			for (i = 0; i < 3; i++) {
				button = [late standardWindowButton:i];
				[button layoutSubtreeIfNeeded]; [button updateLayer];
				CHECK(button.subviews.count == 0 && button.layer.contents == [window standardWindowButton:i].layer.contents);
			}
			CHECK(!strncmp(call("restore", ""), "PASS:", 5) && method_getImplementation(method) == original &&
			    (!vp_layout || method_getImplementation(vp_layout) == vp_original));
			check_restored(window, before, tracking, subviews);
			check_restored(late, before, tracking, subviews);
			[late close];
		}
		CHECK(dlclose(library) == 0);
		test_pump_runloop_until(nil, 1.3);
		CHECK(!probe_dyld_mapped(argv[1]));
		for (cycle = 0; cycle < 4; cycle++) {
			library = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL); CHECK(library);
			call = dlsym(library, "mak4_buttons_call"); CHECK(call);
			CHECK(!strncmp(call("set", argv[2]), "PASS:", 5));
			for (i = 0; i < 3; i++) {
				button = [window standardWindowButton:i];
				[button layoutSubtreeIfNeeded]; [button updateLayer];
				CHECK(button.layer.contents && button.subviews.count == 0 && button.trackingAreas.count == tracking[i] + 1);
			}
			CHECK(!strncmp(call("restore", ""), "PASS:", 5) && dlclose(library) == 0);
			test_pump_runloop_until(nil, 1.3);
			CHECK(!probe_dyld_mapped(argv[1]));
		}
		[window close];
		puts("PASS: eight update cycles and four image reloads preserve native actions, frames, pixels and tracking areas; both render paths replace button contents");
	}
	return 0;
}
