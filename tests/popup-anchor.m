#import <AppKit/AppKit.h>
#include <stdio.h>

#include "../src/menubar/popup-anchor.h"

@interface Lazy : NSObject <NSMenuDelegate>
@property NSUInteger updates;
@end

@implementation Lazy
- (void)menuNeedsUpdate:(NSMenu *)menu
{
	self.updates++;
	[menu removeAllItems];
	[menu addItemWithTitle:@"Generated" action:nil keyEquivalent:@""];
}
@end

int
main(void)
{
	@autoreleasepool {
		NSMenu *menu = [NSMenu new];
		Lazy *delegate;

		[menu addItemWithTitle:@"First" action:nil keyEquivalent:@""];
		[menu itemAtIndex:0].hidden = YES;
		if (mak4_popup_menu_top_padding(menu) != 0)
			return 1;
		if (mak4_popup_menu_location(menu, 10, 100, YES).y != 100)
			return 1;
		if (mak4_popup_menu_location(menu, 10, 100, NO).y !=
		    100 + menu.size.height)
			return 1;
		delegate = [Lazy new];
		menu.delegate = delegate;
		mak4_popup_menu_prepare(menu);
		printf("updates=%lu items=%lu title=%s\n",
		    (unsigned long)delegate.updates,
		    (unsigned long)menu.numberOfItems,
		    [[menu itemAtIndex:0].title UTF8String]);
		if (delegate.updates != 1 || menu.numberOfItems != 1)
			return 2;
		if (![[menu itemAtIndex:0].title isEqualToString:@"Generated"])
			return 2;
		mak4_popup_menu_prepare(menu);
		if (delegate.updates != 2)
			return 2;
	}
	return 0;
}
