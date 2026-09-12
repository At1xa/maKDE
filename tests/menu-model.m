#import <AppKit/AppKit.h>
#include <CoreText/CoreText.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "../src/objc.h"
#include "../src/objc.h"
#include "../src/menubar/menu-model.h"

#define CHECK(e) do { \
	if (!(e)) { \
		fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #e); \
		exit(1); \
	} \
} while (0)

static id
source(NSMenuItem *item, int first)
{
	(void)first;
	return item.attributedTitle.length ? item.attributedTitle : item.title;
}

static NSObject *
build(NSArray *items)
{
	return mak4_menu_model_create(items, source, [NSFont menuBarFontOfSize:16],
	    NSColor.grayColor, NSColor.whiteColor, 7, 40);
}

static id
failsecond(NSMenuItem *item, int first)
{
	if (!first)
		[NSException raise:@"MenuModelFixture" format:@"source unavailable"];
	return item.title;
}

static void
failure(void)
{
	int caught = 0;
	NSMenuItem *a, *b;

	a = [[NSMenuItem alloc] initWithTitle:@"A" action:NULL keyEquivalent:@""];
	b = [[NSMenuItem alloc] initWithTitle:@"B" action:NULL keyEquivalent:@""];
	@try {
		mak4_menu_model_create(@[a, b], failsecond,
		    [NSFont menuBarFontOfSize:16], NSColor.grayColor,
		    NSColor.whiteColor, 7, 40);
	} @catch (NSException *exception) {
		caught = [exception.name isEqual:@"MenuModelFixture"];
	}
	CHECK(caught);
}

static void
geometry(void)
{
	NSObject *model, *later;
	NSMenuItem *first, *hidden, *last;
	const struct Mak4MenuEntry *a, *b;
	NSAttributedString *styled;
	CFArrayRef runs;
	NSDictionary *attributes;
	double width;

	first = [[NSMenuItem alloc] initWithTitle:@"First" action:NULL
	    keyEquivalent:@""];
	hidden = [[NSMenuItem alloc] initWithTitle:@"Hidden" action:NULL
	    keyEquivalent:@""];
	hidden.hidden = YES;
	last = [[NSMenuItem alloc] initWithTitle:@"Last" action:NULL
	    keyEquivalent:@""];
	styled = [[NSAttributedString alloc] initWithString:@"Styled"
	    attributes:@{NSFontAttributeName:[NSFont systemFontOfSize:50],
	    NSForegroundColorAttributeName:NSColor.redColor,
	    NSBaselineOffsetAttributeName:@20}];
	last.attributedTitle = styled;
	model = build(@[first, hidden, last]);
	CHECK(model && mak4_menu_model_count(model) == 2);
	a = mak4_menu_model_entry(model, 0);
	b = mak4_menu_model_entry(model, 1);
	CHECK(a->item == first && b->item == last && b->source == styled);
	CHECK([a->title isEqual:@"First"] && [b->title isEqual:@"Styled"]);
	width = CTLineGetTypographicBounds(a->line, NULL, NULL, NULL);
	CHECK(NSMinX(a->rect) == 7 && NSWidth(a->rect) == ceil(width) + 12);
	CHECK(NSHeight(a->rect) == 40 && NSMinX(b->rect) == NSMaxX(a->rect));
	CHECK(mak4_menu_model_end(model, 0) == NSMaxX(b->rect));
	CHECK(!mak4_menu_model_entry(model, 2));
	runs = CTLineGetGlyphRuns(b->line);
	attributes = (__bridge NSDictionary *)CTRunGetAttributes(
	    CFArrayGetValueAtIndex(runs, 0));
	CHECK(!attributes[NSBaselineOffsetAttributeName]);
	CHECK([attributes[NSFontAttributeName] pointSize] == 16);
	first.title = @"Changed";
	later = build(@[first, last]);
	CHECK([a->title isEqual:@"First"]);
	CHECK([mak4_menu_model_entry(later, 0)->title isEqual:@"Changed"]);
	first.enabled = NO;
	CHECK(!a->item.enabled);
	CHECK(!mak4_menu_model_clear());
}

static CTLineRef
ownership(void)
{
	NSObject *model;
	__weak NSMenuItem *released;
	CTLineRef held;

	@autoreleasepool {
		NSMenuItem *item;

		item = [[NSMenuItem alloc] initWithTitle:@"Held" action:NULL
		    keyEquivalent:@""];
		released = item;
		model = build(@[item]);
		held = CFRetain(mak4_menu_model_entry(model, 0)->line);
	}
	CHECK(released);
	model = nil;
	CHECK(!released);
	return held;
}

int
main(void)
{
	CTLineRef held;

	@autoreleasepool {
		geometry();
		held = ownership();
		failure();
	}
	CHECK(mak4_menu_model_clear());
	CHECK(CTLineGetTypographicBounds(held, NULL, NULL, NULL) > 0);
	CFRelease(held);
	CHECK(!mak4_menu_model_count(nil) && !mak4_menu_model_entry(nil, 0));
	CHECK(mak4_menu_model_end(nil, 7) == 7);
	@autoreleasepool {
		NSObject *empty = build(@[]);

		CHECK(empty && !mak4_menu_model_count(empty));
		CHECK(mak4_menu_model_end(empty, 7) == 7);
	}
	CHECK(mak4_menu_model_clear());
	puts("PASS: menu model geometry, hidden items, panel text style, "
	    "immutable titles, live enabled state and retained line lifetime");
	return 0;
}
