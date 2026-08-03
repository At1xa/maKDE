/* Two disposable windows exercise damage behind a native material. */
#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#include <stdio.h>

static void
pump(double seconds)
{
	NSDate *end = [NSDate dateWithTimeIntervalSinceNow:seconds];
	NSEvent *event;

	while ([end timeIntervalSinceNow] > 0) {
		event = [NSApp nextEventMatchingMask:NSEventMaskAny
		    untilDate:[NSDate dateWithTimeIntervalSinceNow:0.01]
		    inMode:NSDefaultRunLoopMode dequeue:YES];
		if (event)
			[NSApp sendEvent:event];
	}
}

int
main(void)
{
	@autoreleasepool {
		NSRunningApplication *front;
		NSWindow *background, *material;
		NSVisualEffectView *effect;
		CALayer *square;
		NSRect screen, frame;
		int i;

		[NSApplication sharedApplication];
		[NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
		front = NSWorkspace.sharedWorkspace.frontmostApplication;
		screen = NSScreen.screens.firstObject.frame;
		frame = NSMakeRect(NSMidX(screen) - 500, NSMidY(screen) - 100, 1000, 200);
		background = [[NSWindow alloc] initWithContentRect:frame
		    styleMask:NSWindowStyleMaskBorderless
		    backing:NSBackingStoreBuffered defer:NO];
		background.releasedWhenClosed = NO;
		background.backgroundColor = NSColor.darkGrayColor;
		background.contentView.wantsLayer = YES;
		square = [CALayer layer];
		square.backgroundColor = NSColor.whiteColor.CGColor;
		square.frame = CGRectMake(420, 0, 8, 200);
		[background.contentView.layer addSublayer:square];
		frame.origin.y += 60;
		frame.size.height = 80;
		material = [[NSWindow alloc] initWithContentRect:frame
		    styleMask:NSWindowStyleMaskBorderless
		    backing:NSBackingStoreBuffered defer:NO];
		material.releasedWhenClosed = NO;
		material.opaque = NO;
		material.backgroundColor = NSColor.clearColor;
		material.hasShadow = NO;
		effect = [[NSVisualEffectView alloc] initWithFrame:material.contentView.bounds];
		effect.material = NSVisualEffectMaterialSidebar;
		effect.blendingMode = NSVisualEffectBlendingModeBehindWindow;
		effect.state = NSVisualEffectStateActive;
		material.contentView = effect;
		[background orderFront:nil];
		[material orderFront:nil];
		[NSApp activateIgnoringOtherApps:YES];
		pump(0.3);
		for (i = 0; i < 12; i++) {
			[CATransaction begin];
			[CATransaction setDisableActions:YES];
			square.position = CGPointMake(424 + i * 4, 100);
			[CATransaction commit];
			[CATransaction flush];
			pump(0.1);
		}
		[material close];
		[background close];
		[front activateWithOptions:0];
		puts("PASS: native backdrop damage exercised; disposable windows closed");
	}
	return 0;
}
