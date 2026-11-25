#import <AppKit/AppKit.h>

@interface ReopenFixture : NSObject <NSApplicationDelegate>
@property NSString *report;
@property NSWindow *window;
@property NSUInteger reopens;
@end

@implementation ReopenFixture
- (void)write
{
	NSDictionary *state = @{
		@"pid": @(NSProcessInfo.processInfo.processIdentifier),
		@"reopens": @(self.reopens),
		@"visibleWindow": @(self.window.visible)
	};

	[[NSJSONSerialization dataWithJSONObject:state options:0 error:nil]
	    writeToFile:self.report atomically:YES];
}

- (void)applicationDidFinishLaunching:(NSNotification *)note
{
	(void)note;
	[self write];
	[NSTimer scheduledTimerWithTimeInterval:60 repeats:NO
	    block:^(NSTimer *unused) {
		(void)unused;
		[NSApp terminate:nil];
	    }];
}

- (BOOL)applicationShouldOpenUntitledFile:(NSApplication *)sender
{
	(void)sender;
	return NO;
}

- (BOOL)applicationShouldHandleReopen:(NSApplication *)sender
    hasVisibleWindows:(BOOL)visible
{
	(void)sender;
	(void)visible;
	++self.reopens;
	if (!self.window) {
		self.window = [[NSWindow alloc]
		    initWithContentRect:NSMakeRect(200, 200, 320, 160)
		    styleMask:NSWindowStyleMaskTitled |
		    NSWindowStyleMaskClosable
		    backing:NSBackingStoreBuffered defer:NO];
		self.window.releasedWhenClosed = NO;
		self.window.title = @"mak4 reopen test";
	}
	[self.window makeKeyAndOrderFront:nil];
	[self write];
	return NO;
}
@end

int
main(int argc, char **argv)
{
	@autoreleasepool {
		ReopenFixture *delegate;

		if (argc != 2)
			return 2;
		[NSApplication sharedApplication];
		delegate = [ReopenFixture new];
		delegate.report = [NSString stringWithUTF8String:argv[1]];
		NSApp.delegate = delegate;
		[NSApp run];
		return 0;
	}
}
