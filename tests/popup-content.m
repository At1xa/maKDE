#import <AppKit/AppKit.h>
#include <stdio.h>
#include <stdlib.h>

#include "../src/menubar/popup-place.h"
#include "../src/menubar/popup-content.h"

@interface PopupRoot : NSView
@end
@implementation PopupRoot
- (BOOL)isFlipped
{
	return YES;
}
@end

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); \
    exit(1); \
} } while (0)

int
main(void)
{
	@autoreleasepool {
		NSWindow *window;
		NSView *root, *body, *helper, *hidden;
		struct PopupMargin margin;
		NSPoint placed;
		NSRect slot = NSMakeRect(1218, 844, 30, 48);
		int ready;

		[NSApplication sharedApplication];
		[NSApp setActivationPolicy:
		    NSApplicationActivationPolicyProhibited];
		window = [[NSWindow alloc] initWithContentRect:
		    NSMakeRect(0, 0, 510, 817)
		    styleMask:NSWindowStyleMaskBorderless
		    backing:NSBackingStoreBuffered defer:YES];
		window.releasedWhenClosed = NO;
		root = [[PopupRoot alloc]
		    initWithFrame:NSMakeRect(0, 0, 510, 817)];
		window.contentView = root;
		[root addSubview:[[NSView alloc] initWithFrame:root.bounds]];
		body = [[NSView alloc]
		    initWithFrame:NSMakeRect(186, 1, 298, 75)];
		[root addSubview:body];
		helper = [[NSView alloc]
		    initWithFrame:NSMakeRect(31, 774, 288, 22)];
		[root addSubview:helper];
		hidden = [[NSView alloc]
		    initWithFrame:NSMakeRect(0, 0, 500, 800)];
		hidden.hidden = YES;
		[root addSubview:hidden];
		margin = mak4_popup_content(window, &ready);
		CHECK(ready && margin.left == 186 && margin.right == 26);
		CHECK(margin.top == 1);
		placed = popup_place(slot, 842, NSMakeRect(0, 0, 1440, 900),
		    window.frame.size, margin, 8);
		CHECK(placed.x + margin.left + 149 == NSMidX(slot));
		CHECK(placed.y - margin.top == 842);
		helper.frame = NSMakeRect(191, 49, 288, 22);
		margin = mak4_popup_content(window, &ready);
		CHECK(ready && margin.left == 186 && margin.right == 26);
		[body removeFromSuperview];
		[helper removeFromSuperview];
		margin = mak4_popup_content(window, &ready);
		CHECK(!ready && margin.left == 0 && margin.right == 0);
		[window close];
	}
	puts("PASS: popup body stays centred independently of helper views");
	return 0;
}
