#import <AppKit/AppKit.h>
#include <CoreText/CoreText.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <stdlib.h>

#include "menu-model.h"

static Class modelclass;
ptrdiff_t mak4_menu_model_offset;
static unsigned long live;

static struct Mak4MenuModel *
data(__unsafe_unretained id model)
{
	return (struct Mak4MenuModel *)((char *)(__bridge void *)model +
	    mak4_menu_model_offset);
}

static void
destroy(__unsafe_unretained id model, SEL selector)
{
	struct Mak4MenuModel *s;
	struct Mak4MenuEntry *entry;
	NSUInteger i;
	struct objc_super super = {model, NSObject.class};

	s = data(model);
	for (i = 0; i < s->count; i++) {
		entry = &s->entries[i];
		if (entry->line)
			CFRelease(entry->line);
		if (entry->highlightedLine)
			CFRelease(entry->highlightedLine);
		*entry = (struct Mak4MenuEntry){0};
	}
	free(s->entries);
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super, selector);
	live--;
}

static Class
createclass(void)
{
	Class type;
	Method method;
	SEL selector;
	char name[96];
	unsigned suffix = 0;
	uint8_t alignment;

	do {
		snprintf(name, sizeof(name), "MAK4MenuModel_%p_%u",
		    (void *)&modelclass, suffix++);
	} while (objc_lookUpClass(name));
	type = objc_allocateClassPair(NSObject.class, name, 0);
	if (!type)
		return Nil;
	for (alignment = 0; ((size_t)1 << alignment) < sizeof(void *); alignment++)
		;
	selector = sel_registerName("dealloc");
	method = class_getInstanceMethod(NSObject.class, selector);
	if (!class_addIvar(type, "data", sizeof(struct Mak4MenuModel), alignment,
	    @encode(struct Mak4MenuModel)) || !method ||
	    !class_addMethod(type, selector, (IMP)destroy,
	    method_getTypeEncoding(method))) {
		objc_disposeClassPair(type);
		return Nil;
	}
	objc_registerClassPair(type);
	mak4_menu_model_offset = ivar_getOffset(class_getInstanceVariable(type, "data"));
	return type;
}

NSObject *
mak4_menu_model_create(NSArray<NSMenuItem *> *items,
    id (*source)(NSMenuItem *, int), NSFont *font, NSColor *foreground,
    NSColor *highlight, double start, double height)
{
	NSObject *model;
	struct Mak4MenuModel *s;
	struct Mak4MenuEntry *entry;
	NSMenuItem *item, *first;
	id title;
	NSString *plain;
	NSMutableAttributedString *text;
	double width;
	CGFloat ascent, descent;

	if (!modelclass && !(modelclass = createclass()))
		return nil;
	model = [modelclass alloc];
	if (!model)
		return nil;
	live++;
	model = [model init];
	if (!model)
		return nil;
	s = data(model);
	if (items.count) {
		s->entries = calloc(items.count, sizeof(*s->entries));
		if (!s->entries)
			return nil;
	}
	first = items.firstObject;
	for (item in items) {
		if (item.hidden)
			continue;
		entry = &s->entries[s->count++];
		title = source(item, item == first);
		plain = [title isKindOfClass:NSAttributedString.class] ?
		    [title string] : title;
		/* The owner's attributed styling must not move panel text. */
		text = [[NSMutableAttributedString alloc] initWithString:plain ?: @""];
		if (text.length)
			[text addAttributes:@{NSFontAttributeName:font,
			    NSForegroundColorAttributeName:foreground}
			    range:NSMakeRange(0, text.length)];
		entry->line = CTLineCreateWithAttributedString(
		    (__bridge CFAttributedStringRef)text);
		if (!entry->line)
			return nil;
		if (text.length)
			[text addAttribute:NSForegroundColorAttributeName
			    value:highlight range:NSMakeRange(0, text.length)];
		entry->highlightedLine = CTLineCreateWithAttributedString(
		    (__bridge CFAttributedStringRef)text);
		if (!entry->highlightedLine)
			return nil;
		width = CTLineGetTypographicBounds(entry->line, &ascent, &descent, NULL);
		entry->item = item;
		entry->source = title;
		entry->title = text.string;
		/* Breeze menubaritem hint margins: six points on each side. */
		entry->rect = NSMakeRect(start, 0, ceil(width) + 12, height);
		entry->ascent = ascent;
		entry->descent = descent;
		start += entry->rect.size.width;
	}
	return model;
}

double
mak4_menu_model_end(NSObject *model, double fallback)
{
	NSUInteger count;

	count = mak4_menu_model_count(model);
	return count ? NSMaxX(data(model)->entries[count - 1].rect) : fallback;
}

int
mak4_menu_model_clear(void)
{
	if (live)
		return 0;
	if (modelclass)
		objc_disposeClassPair(modelclass);
	modelclass = Nil;
	mak4_menu_model_offset = 0;
	return 1;
}
