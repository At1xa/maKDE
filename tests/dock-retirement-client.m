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
- (void)enter:(NSTimer *)timer;
- (void)leave:(NSTimer *)timer;
- (void)settle:(NSTimer *)timer;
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
- (void)enter:(NSTimer *)timer
{
	(void)timer;
	[window toggleFullScreen:nil];
}
- (void)leave:(NSTimer *)timer
{
	(void)timer;
	fprintf(report, "fullscreen=%d\n",
	    (window.styleMask & NSWindowStyleMaskFullScreen) != 0);
	[window toggleFullScreen:nil];
	fflush(report);
}
- (void)settle:(NSTimer *)timer
{
	(void)timer;
	fprintf(report, "windowed=%d\n",
	    !(window.styleMask & NSWindowStyleMaskFullScreen));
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
		    NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable
		    backing:NSBackingStoreBuffered defer:NO];
		window.collectionBehavior =
		    NSWindowCollectionBehaviorFullScreenPrimary;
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
		[NSTimer scheduledTimerWithTimeInterval:4 target:fixture
		    selector:@selector(enter:) userInfo:nil repeats:NO];
		[NSTimer scheduledTimerWithTimeInterval:6 target:fixture
		    selector:@selector(leave:) userInfo:nil repeats:NO];
		[NSTimer scheduledTimerWithTimeInterval:8 target:fixture
		    selector:@selector(settle:) userInfo:nil repeats:NO];
		[NSTimer scheduledTimerWithTimeInterval:14 target:fixture
		    selector:@selector(stop:) userInfo:nil repeats:NO];
		fprintf(report, "pid=%d\n", getpid());
		fflush(report);
		[NSApp run];
		NSApp.dockTile.badgeLabel = nil;
		fclose(report);
	}
	return 0;
}
