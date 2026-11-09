#import <AppKit/AppKit.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "../src/objc.h"
#include "../src/menubar/status-navigation.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); \
    exit(1); \
} } while (0)

@interface NavigationRoot : NSView
@property(copy) NSArray *controls;
@property unsigned first, second;
@end
@implementation NavigationRoot
- (NSArray *)accessibilityChildren { return self.controls; }
- (void)press:(NSButton *)sender
{
	if (sender.tag)
		++_second;
	else
		++_first;
}
@end

@interface InvalidControl : NSAccessibilityElement
@end
@implementation InvalidControl
- (NSString *)accessibilityRole { return NSAccessibilityButtonRole; }
- (BOOL)isAccessibilityEnabled { return YES; }
- (NSRect)accessibilityFrame { return NSMakeRect(NAN, 0, 1, 1); }
- (BOOL)accessibilityPerformPress { CHECK(0); return NO; }
@end

static int
key(NavigationRoot *root, unsigned code, unsigned long flags)
{
	return mak4_status_navigate(root, 10, code, flags, -1,
	    ^(NSEvent *event) { (void)event; });
}

int
main(void)
{
	@autoreleasepool {
		NavigationRoot *root;
		NSButton *first, *second, *replacement;

		[NSApplication sharedApplication];
		root = [[NavigationRoot alloc] initWithFrame:NSMakeRect(0, 0, 80, 22)];
		first = [[NSButton alloc] initWithFrame:NSMakeRect(0, 0, 40, 22)];
		second = [[NSButton alloc] initWithFrame:NSMakeRect(40, 0, 40, 22)];
		first.tag = 0;
		second.tag = 1;
		for (NSButton *button in @[first, second]) {
			button.target = root;
			button.action = @selector(press:);
			[root addSubview:button];
		}
		root.controls = @[[InvalidControl new], first, second];
		CHECK(!key(root, 49, 0));
		CHECK(key(root, 48, 0) && key(root, 49, 0));
		CHECK(root.first == 1 && root.second == 0);
		CHECK(key(root, 48, 1UL << 17) && key(root, 36, 0));
		CHECK(root.second == 1);
		CHECK(key(root, 124, 0) && key(root, 49, 0));
		CHECK(root.first == 2);
		root.controls = @[second, first];
		CHECK(key(root, 49, 0) && root.first == 3);
		replacement = [[NSButton alloc] initWithFrame:first.frame];
		replacement.tag = 0;
		replacement.target = root;
		replacement.action = @selector(press:);
		[root addSubview:replacement];
		root.controls = @[second, replacement];
		CHECK(!key(root, 49, 0));
		CHECK(root.first == 3 && root.second == 1);
		CHECK(key(root, 123, 0) && key(root, 49, 0));
		CHECK(root.first == 4);
		replacement.enabled = NO;
		CHECK(!key(root, 49, 0) && root.first == 4);
		CHECK(key(root, 48, 0) && key(root, 49, 0));
		CHECK(root.second == 2);
		CHECK(key(root, 48, 0) && key(root, 49, 0));
		CHECK(root.second == 3 && root.first == 4);
		CHECK(key(root, 48, 1UL << 17) && key(root, 49, 0));
		CHECK(root.second == 4);
		second.enabled = NO;
		CHECK(!key(root, 48, 0) && !key(root, 49, 0));
		second.enabled = YES;
		CHECK(!key(root, 49, 0));
		CHECK(key(root, 48, 0) && key(root, 49, 0));
		CHECK(root.second == 5);
		CHECK(!key(root, 0, 0));
	}
	puts("PASS: keyboard identity, reorder, replacement and disabled controls");
	return 0;
}
