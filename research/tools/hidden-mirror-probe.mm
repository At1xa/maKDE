// The alpha-0 source must receive clicks while its CALayerHost mirror stays visible.
#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#include "../../src/menubar/remote-surface.hpp"
#include "../../src/arg.h"
#include <string>
extern "C" int SLSMainConnectionID(void);
extern "C" int SLSSetWindowTags(int, int, uint64_t *, int);
extern "C" int SLSSetWindowListSystemAlpha(int, const int *, const float *, int);
char *argv0;
static char mirrorReport[256] = "Mirror probe has not run.\n";

@interface Counter : NSView
@property int downs;
@end
@implementation Counter
- (BOOL)acceptsFirstMouse:(NSEvent *)event { return YES; }
- (void)mouseDown:(NSEvent *)event { self.downs++; }
@end

static void
pump(double seconds)
{
	NSDate *until = [NSDate dateWithTimeIntervalSinceNow:seconds];
	while ([until timeIntervalSinceNow] > 0) {
		NSEvent *e = [NSApp nextEventMatchingMask:NSEventMaskAny untilDate:until inMode:NSDefaultRunLoopMode dequeue:YES];
		if (e)
			[NSApp sendEvent:e];
	}
}

int main(int argc, char **argv)
{
	int system = 0;
	ARGBEGIN {
	case 's':
		system = 1;
		break;
	default:
		fputs("usage: hidden-mirror-probe [-s]\n", stderr);
		return 2;
	} ARGEND
	if (argc) {
		fputs("usage: hidden-mirror-probe [-s]\n", stderr);
		return 2;
	}
	@autoreleasepool {
		BOOL existingApplication = NSApp != nil;
		[NSApplication sharedApplication];
		if (!existingApplication)
			[NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
		NSRect screen = NSScreen.mainScreen.frame, r = NSMakeRect(NSMidX(screen) - 100, NSMidY(screen) - 30, 200, 60);
		if (NSIsEmptyRect(screen)) {
			snprintf(mirrorReport, sizeof mirrorReport, "ERROR: no desktop screen; mirror not tested.\n");
			fputs("hidden-mirror-probe: no desktop screen; mirror not tested\n", stderr);
			return 3;
		}
		NSWindow *slot = [[NSWindow alloc] initWithContentRect:r styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO];
		NSWindow *source = [[NSWindow alloc] initWithContentRect:r styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO];
		slot.releasedWhenClosed = source.releasedWhenClosed = NO;
		slot.level = NSStatusWindowLevel + 1;
		source.level = NSStatusWindowLevel + 2;
		slot.backgroundColor = NSColor.clearColor;
		slot.opaque = NO;
		Counter *slotView = [Counter new], *sourceView = [Counter new];
		slot.contentView = slotView;
		source.contentView = sourceView;
		sourceView.wantsLayer = YES;
		sourceView.layer.backgroundColor = NSColor.redColor.CGColor;
		CALayer *bar = [CALayer layer];
		bar.frame = CGRectMake(20, 25, 160, 10);
		bar.backgroundColor = NSColor.whiteColor.CGColor;
		[sourceView.layer addSublayer:bar];
		[source orderFrontRegardless];
		[slot orderFrontRegardless];
		[source orderFrontRegardless];
		[NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.2]];
		uint32_t context = remoteSurface::context(source);
		if (!context) {
			snprintf(mirrorReport, sizeof mirrorReport, "ERROR: source has no hosting context; window %ld.\n", (long)source.windowNumber);
			fprintf(stderr, "screen %.0fx%.0f; source window %ld; visible %d; layer %s\n",
			    screen.size.width, screen.size.height, (long)source.windowNumber,
			    source.visible, NSStringFromClass(sourceView.layer.class).UTF8String);
			fputs("hidden-mirror-probe: source has no hosting context\n", stderr);
			[source close];
			[slot close];
			return 1;
		}
		slotView.wantsLayer = YES;
		CALayer *host = [NSClassFromString(@"CALayerHost") layer];
		[host setValue:@(context) forKey:@"contextId"];
		host.frame = slotView.bounds;
		slotView.layer.sublayers = @[host];
		uint64_t tags[2] = {1ull << 61, 0};
		if (SLSSetWindowTags(SLSMainConnectionID(), (int)source.windowNumber, tags, 64)) {
			snprintf(mirrorReport, sizeof mirrorReport, "ERROR: cannot tag source window.\n");
			fputs("hidden-mirror-probe: cannot tag source window\n", stderr);
			[source close];
			[slot close];
			return 1;
		}
		[source setFrameOrigin:NSMakePoint(-20000, -20000)];
		printf("context %u; mirror-only control for 3 s\n", context);
		fflush(stdout);
		pump(3);
		slotView.downs = sourceView.downs = 0;
		if (system) {
			int window = (int)source.windowNumber;
			float alpha = 0;
			if (SLSSetWindowListSystemAlpha(SLSMainConnectionID(), &window, &alpha, 1)) {
				snprintf(mirrorReport, sizeof mirrorReport, "ERROR: cannot set system alpha.\n");
				fputs("hidden-mirror-probe: cannot set system alpha\n", stderr);
				[source close];
				[slot close];
				return 1;
			}
		} else {
			source.alphaValue = 0;
		}
		[source setFrameOrigin:r.origin];
		[source orderFrontRegardless];
		printf("%s alpha 0 over slot for 10 s; click the mirror\n", system ? "system" : "client");
		fflush(stdout);
		pump(10);
		printf("clicks: source %d, slot %d\n", sourceView.downs, slotView.downs);
		snprintf(mirrorReport, sizeof mirrorReport, "Mirror context %u; %s alpha 0; source clicks %d; slot clicks %d.\n",
		    context, system ? "system" : "client", sourceView.downs, slotView.downs);
		[source close];
		[slot close];
		return 0;
	}
}

#ifdef MAK4_MIRROR_INJECTED
extern "C" __attribute__((visibility("default"))) const char *
mak4_hidden_mirror_call(const char *command, const char *)
{
	if (!strcmp(command, "client") || !strcmp(command, "system")) {
		BOOL system = !strcmp(command, "system");
		dispatch_async(dispatch_get_main_queue(), ^{
			char name[] = "hidden-mirror-probe", option[] = "-s";
			char *arguments[] = {name, system ? option : nullptr, nullptr};
			main(system ? 2 : 1, arguments);
		});
		return "Mirror probe scheduled for 13 seconds.\n";
	}
	static thread_local std::string report;
	auto *reply = &report;
	dispatch_sync(dispatch_get_main_queue(), ^{ *reply = mirrorReport; });
	return report.c_str();
}
#endif
