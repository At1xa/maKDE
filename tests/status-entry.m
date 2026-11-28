#define TEST_APPKIT
#include "helpers.h"
#include <math.h>
#include <stdint.h>
#include "../src/objc.h"
#include "../src/menubar/status-canvas.h"
#include "../src/menubar/status-entry.h"

static unsigned destroyed;
@interface EntryView : NSView
@end
@implementation EntryView
- (void)dealloc { destroyed++; CHECK(!mak4_status_entry_clear()); }
@end

static void ownership(void) {
	__weak NSView *view;
	__weak NSStatusItem *item;
	__weak NSObject *record;
	IOSurfaceRef pixels;

	@autoreleasepool {
		NSObject *entry = mak4_status_entry_create();
		struct Mak4StatusEntry *s;
		CGContextRef ctx;
		CHECK(entry);
		record = entry; s = mak4_status_entry_data(entry);
		CHECK(isnan(s->popupEdge) && !s->root && !s->identity && !s->pixels && !s->canvas.context && !s->dirty);
		@autoreleasepool {
			NSView *root = [EntryView new];
			NSStatusItem *owner = (NSStatusItem *)[NSObject new];
			view = root; item = owner;
			mak4_status_entry_assign(&s->root, root);
			mak4_status_entry_set_item(s, owner);
		}
		CHECK(view && !item && !s->item);
		ctx = mak4_status_canvas_begin(&s->canvas, 30, 48); CHECK(ctx);
		CGContextSetRGBFillColor(ctx, 1, 0, 0, 1);
		CGContextFillRect(ctx, CGRectMake(0, 0, 30, 48));
		s->pixels = mak4_status_canvas_finish(&s->canvas, NULL); CHECK(s->pixels);
		pixels = (IOSurfaceRef)CFRetain(s->pixels);
		CHECK(!mak4_status_entry_clear());
	}
	CHECK(!record && !view && destroyed == 1 && IOSurfaceGetWidth(pixels) == 30 && IOSurfaceGetHeight(pixels) == 48);
	CFRelease(pixels);
	CHECK(mak4_status_entry_clear());
}

int main(void) {
	@autoreleasepool { test_app_init(0); ownership(); }
	@autoreleasepool { NSObject *entry = mak4_status_entry_create(); CHECK(entry && isnan(mak4_status_entry_data(entry)->popupEdge)); }
	CHECK(mak4_status_entry_clear() && mak4_status_entry_clear());
	puts("PASS: typed status storage, weak item, retained roots, canvas and pixel cleanup, reentrant destruction and class recreation");
	return 0;
}
