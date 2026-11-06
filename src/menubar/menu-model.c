#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>

#include "../objc.h"
#include "menu-model.h"

static Class modelclass;
ptrdiff_t mak4_menu_model_offset;
static unsigned long live;
/* NSForegroundColorAttributeName: an NSColor, as AppKit sets it. */
#define COLOR ((CFStringRef)STR("NSColor"))

static struct Mak4MenuModel *
data(id model)
{
	return (struct Mak4MenuModel *)((char *)model + mak4_menu_model_offset);
}

static void
release(const void *object)
{
	if (object)
		CFRelease(object);
}

static void
destroy(id model, SEL selector)
{
	struct Mak4MenuModel *s;
	struct Mak4MenuEntry *entry;
	unsigned long i;
	struct objc_super super = {model, objc_getClass("NSObject")};

	s = data(model);
	for (i = 0; i < s->count; i++) {
		entry = &s->entries[i];
		release(entry->line);
		release(entry->highlightedLine);
		release(entry->item);
		release(entry->source);
		release(entry->title);
	}
	free(s->entries);
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super, selector);
	live--;
}

static Class
createclass(void)
{
	Class type, object = objc_getClass("NSObject");
	Method method;
	SEL selector;
	char name[96];
	unsigned suffix = 0;
	uint8_t alignment;

	do {
		snprintf(name, sizeof(name), "MAK4MenuModel_%p_%u",
		    (void *)&modelclass, suffix++);
	} while (objc_lookUpClass(name));
	type = objc_allocateClassPair(object, name, 0);
	if (!type)
		return Nil;
	for (alignment = 0; ((size_t)1 << alignment) < sizeof(void *); alignment++)
		;
	selector = sel_registerName("dealloc");
	method = class_getInstanceMethod(object, selector);
	if (!class_addIvar(type, "data", sizeof(struct Mak4MenuModel), alignment,
	    "{Mak4MenuModel=^vQ}") || !method ||
	    !class_addMethod(type, selector, (IMP)destroy,
	    method_getTypeEncoding(method))) {
		objc_disposeClassPair(type);
		return Nil;
	}
	objc_registerClassPair(type);
	mak4_menu_model_offset = ivar_getOffset(class_getInstanceVariable(type, "data"));
	return type;
}

/* A plain-text copy: the owner's attributed styling must not move panel
 * text. Owned. */
static CFMutableAttributedStringRef
styled(id title, id font, id color)
{
	CFStringRef plain = (CFStringRef)title;
	CFMutableAttributedStringRef text;

	if (title && MSG1(BOOL, title, "isKindOfClass:", id,
	    CLS("NSAttributedString")))
		plain = (CFStringRef)MSG(id, title, "string");
	text = CFAttributedStringCreateMutable(NULL, 0);
	if (!text)
		return NULL;
	CFAttributedStringReplaceString(text, CFRangeMake(0, 0),
	    plain ? plain : CFSTR(""));
	if (CFAttributedStringGetLength(text)) {
		CFAttributedStringSetAttribute(text,
		    CFRangeMake(0, CFAttributedStringGetLength(text)),
		    kCTFontAttributeName, (CFTypeRef)font);
		CFAttributedStringSetAttribute(text,
		    CFRangeMake(0, CFAttributedStringGetLength(text)),
		    COLOR, (CFTypeRef)color);
	}
	return text;
}

static int
fill(struct Mak4MenuEntry *entry, id item, id title, id font, id foreground,
    id highlight, double start, double height)
{
	CFMutableAttributedStringRef text;
	CFIndex length;
	double width;
	CGFloat ascent, descent;

	text = styled(title, font, foreground);
	if (!text)
		return 0;
	entry->item = (id)CFRetain(item);
	entry->source = title ? (id)CFRetain(title) : 0;
	entry->title = (id)CFStringCreateCopy(NULL,
	    CFAttributedStringGetString(text));
	entry->line = CTLineCreateWithAttributedString(text);
	length = CFAttributedStringGetLength(text);
	if (length)
		CFAttributedStringSetAttribute(text, CFRangeMake(0, length),
		    COLOR, (CFTypeRef)highlight);
	entry->highlightedLine = CTLineCreateWithAttributedString(text);
	CFRelease(text);
	if (!entry->line || !entry->highlightedLine)
		return 0;
	width = CTLineGetTypographicBounds(entry->line, &ascent, &descent, NULL);
	/* Breeze menubaritem hint margins: six points on each side. */
	entry->rect = CGRectMake(start, 0, ceil(width) + 12, height);
	entry->ascent = ascent;
	entry->descent = descent;
	return 1;
}

/* Autoreleased, as ARC callers expect from a plain function. */
id
mak4_menu_model_create(id items, id (*source)(OBJ(NSMenuItem) item,
    int first), id font, id foreground, id highlight, double start,
    double height)
{
	id model, item, first;
	struct Mak4MenuModel *s;
	struct Mak4MenuEntry *entry;
	unsigned long i, n;

	if (!modelclass && !(modelclass = createclass()))
		return 0;
	model = MSG(id, (id)modelclass, "alloc");
	if (!model)
		return 0;
	live++;
	model = MSG(id, model, "init");
	if (!model)
		return 0;
	MSG(id, model, "autorelease");
	s = data(model);
	n = MSG(unsigned long, items, "count");
	if (n && !(s->entries = calloc(n, sizeof(*s->entries))))
		return 0;
	first = MSG(id, items, "firstObject");
	for (i = 0; i < n; i++) {
		item = MSG1(id, items, "objectAtIndex:", unsigned long, i);
		if (MSG(BOOL, item, "isHidden"))
			continue;
		entry = &s->entries[s->count++];
		if (!fill(entry, item, source(item, item == first), font,
		    foreground, highlight, start, height))
			return 0;
		start += entry->rect.size.width;
	}
	return model;
}

double
mak4_menu_model_end(OBJ(NSObject) model, double fallback)
{
	unsigned long count;

	count = mak4_menu_model_count(model);
	return count ? CGRectGetMaxX(data(model)->entries[count - 1].rect) :
	    fallback;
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
