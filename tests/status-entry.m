#import <AppKit/AppKit.h>
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "../src/objc.h"
#include "../src/menubar/status-canvas.h"
#include "../src/menubar/status-entry.h"

#define CHECK(e) do { \
	if (!(e)) { \
		fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #e); \
		exit(1); \
	} \
} while (0)

static unsigned destroyed;
@interface EntryView : NSView
@end
@implementation EntryView
- (void)dealloc {
	destroyed++;
	CHECK(!mak4_status_entry_clear());
}
@end

static void
ownership(void)
{
	NSObject *entry;
	struct Mak4StatusEntry *s;
	__weak NSView *view;
	__weak NSStatusItem *item;
	__weak NSObject *record;
	CGContextRef context;
	IOSurfaceRef pixels;

	@autoreleasepool {
		entry = mak4_status_entry_create();
		CHECK(entry);
		record = entry;
		s = mak4_status_entry_data(entry);
		CHECK(isnan(s->popupEdge) && !s->root && !s->identity);
		CHECK(!s->pixels && !s->canvas.context && !s->dirty);
		@autoreleasepool {
			NSView *root = [EntryView new];
			/* No native status-bar ownership can extend this fixture's life. */
			NSStatusItem *owner = (NSStatusItem *)[NSObject new];

			view = root;
			item = owner;
			mak4_status_entry_assign(&s->root, root);
			mak4_status_entry_set_item(s, owner);
		}
		CHECK(view && !item && !s->item);
		context = mak4_status_canvas_begin(&s->canvas, 30, 48);
		CHECK(context);
		CGContextSetRGBFillColor(context, 1, 0, 0, 1);
		CGContextFillRect(context, CGRectMake(0, 0, 30, 48));
		s->pixels = mak4_status_canvas_finish(&s->canvas, NULL);
		CHECK(s->pixels);
		pixels = (IOSurfaceRef)CFRetain(s->pixels);
		CHECK(!mak4_status_entry_clear());
		entry = nil;
	}
	CHECK(!record && !view && destroyed == 1);
	CHECK(IOSurfaceGetWidth(pixels) == 30 && IOSurfaceGetHeight(pixels) == 48);
	CFRelease(pixels);
	CHECK(mak4_status_entry_clear());
}

int
main(void)
{
	@autoreleasepool {
		[NSApplication sharedApplication];
		[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
		ownership();
	}
	@autoreleasepool {
		NSObject *entry = mak4_status_entry_create();

		CHECK(entry && isnan(mak4_status_entry_data(entry)->popupEdge));
	}
	CHECK(mak4_status_entry_clear());
	CHECK(mak4_status_entry_clear());
	puts("PASS: typed status storage, weak item, retained roots, canvas and "
	    "pixel cleanup, reentrant destruction and class recreation");
	return 0;
}
