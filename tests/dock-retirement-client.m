#import <AppKit/AppKit.h>
#include <stdio.h>
#include <unistd.h>

static NSWindow *window;
static FILE *report;

@interface RetirementFixture : NSObject
- (void)minimize:(NSTimer *)timer;
- (void)restore:(NSTimer *)timer;
- (void)stop:(NSTimer *)timer;
- (void)check:(NSTimer *)timer;
@end

@implementation RetirementFixture
- (void)minimize:(NSTimer *)timer
{
	(void)timer;
	[window miniaturize:nil];
	fprintf(report, "minimize_requested=1\n");
	fflush(report);
}
- (void)restore:(NSTimer *)timer
{
	(void)timer;
	fprintf(report, "minimized=%d\n", window.miniaturized);
	[window deminiaturize:nil];
	fflush(report);
}
- (void)check:(NSTimer *)timer
{
	(void)timer;
	fprintf(report, "restored=%d\n", !window.miniaturized);
	fflush(report);
}
- (void)stop:(NSTimer *)timer
{
	(void)timer;
	[window close];
	[NSApp stop:nil];
}
@end

int
main(int argc, char **argv)
{
	@autoreleasepool {
		RetirementFixture *fixture;

		if (argc != 2 || !(report = fopen(argv[1], "w")))
			return 2;
		[NSApplication sharedApplication];
		[NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
		[NSApp finishLaunching];
		window = [[NSWindow alloc] initWithContentRect:NSMakeRect(80, 80,
		    240, 100) styleMask:NSWindowStyleMaskTitled |
		    NSWindowStyleMaskMiniaturizable backing:NSBackingStoreBuffered
		    defer:NO];
		window.releasedWhenClosed = NO;
		window.title = @"Dock retirement fixture";
		[window orderBack:nil];
		NSApp.dockTile.badgeLabel = @"probe";
		fixture = [RetirementFixture new];
		[NSTimer scheduledTimerWithTimeInterval:1 target:fixture
		    selector:@selector(minimize:) userInfo:nil repeats:NO];
		[NSTimer scheduledTimerWithTimeInterval:2 target:fixture
		    selector:@selector(restore:) userInfo:nil repeats:NO];
		[NSTimer scheduledTimerWithTimeInterval:3 target:fixture
		    selector:@selector(check:) userInfo:nil repeats:NO];
		[NSTimer scheduledTimerWithTimeInterval:12 target:fixture
		    selector:@selector(stop:) userInfo:nil repeats:NO];
		fprintf(report, "pid=%d\n", getpid());
		fflush(report);
		[NSApp run];
		NSApp.dockTile.badgeLabel = nil;
		fclose(report);
	}
	return 0;
}
