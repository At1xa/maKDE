#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#include <stdio.h>

@interface MAK4TaskApplet : NSView
- (instancetype)initWithAssets:(NSString *)directory model:(id)model;
@property(nonatomic, copy) NSArray *items;
@end

int
main(int argc, char **argv)
{
	@autoreleasepool {
		NSMutableArray *items = [NSMutableArray new];
		NSMutableArray *views = [NSMutableArray new];
		NSObject *model = [NSObject new];
		NSString *assets;
		double start, initialized, populated;
		unsigned i;

		if (argc != 2) {
			fputs("usage: task-construction-probe ROOT\n", stderr);
			return 2;
		}
		[NSApplication sharedApplication];
		[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
		assets = [@(argv[1]) stringByAppendingPathComponent:@"assets/tasks"];
		for (NSRunningApplication *app in
		    NSWorkspace.sharedWorkspace.runningApplications) {
			NSString *url;

			if (app.activationPolicy != NSApplicationActivationPolicyRegular ||
			    !app.bundleURL)
				continue;
			url = app.bundleURL.absoluteString;
			[items addObject:@{@"id":url, @"url":url,
			    @"label":app.localizedName ?: @"", @"role":@"application",
			    @"running":@YES, @"active":@NO}];
		}
		printf("items=%lu\n", (unsigned long)items.count);
		for (i = 0; i < 3; i++) {
			MAK4TaskApplet *view;

			start = CACurrentMediaTime();
			view = [[MAK4TaskApplet alloc]
			    initWithAssets:assets model:model];
			initialized = CACurrentMediaTime();
			view.items = items;
			populated = CACurrentMediaTime();
			[views addObject:view];
			printf("view=%u initMs=%.3f itemsMs=%.3f\n", i,
			    (initialized - start) * 1000,
			    (populated - initialized) * 1000);
		}
	}
	return 0;
}
