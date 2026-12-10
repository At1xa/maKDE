#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../objc-hook.h"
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
	return (struct Mak4MenuModel *)((char *)model +
	                                mak4_menu_model_offset);
}

static void
destroy(id model, SEL selector)
{
	struct Mak4MenuModel *s = data(model);
	struct Mak4MenuEntry *e;
	struct objc_super super = { model, objc_getClass("NSObject") };
	unsigned long i, j;

	for (i = 0; i < s->count; i++) {
		e = &s->entries[i];
		const void *refs[] = { e->line, e->highlightedLine, e->item,
		                       e->source, e->title };
		for (j = 0; j < 5; j++)
			if (refs[j])
				CFRelease(refs[j]);
	}
	free(s->entries);
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super,
	                                                        selector);
	live--;
}

static Class
createclass(void)
{
	Class type = mak4_class_allocate(objc_getClass("NSObject"),
	                                 "MAK4MenuModel_", &modelclass);

	if (!type)
		return Nil;
	if (!mak4_class_ivar(type, "data", sizeof(struct Mak4MenuModel),
	                     "{Mak4MenuModel=^vQ}") ||
	    !mak4_class_method(type, "dealloc", (IMP)destroy, NULL)) {
		objc_disposeClassPair(type);
		return Nil;
	}
	objc_registerClassPair(type);
	mak4_menu_model_offset =
		ivar_getOffset(class_getInstanceVariable(type, "data"));
	return type;
}

/* A plain-text copy: the owner's attributed styling must not move panel text.
 * Owned. */
static CFMutableAttributedStringRef
styled(id title, id font, id color)
{
	CFStringRef plain =
		(CFStringRef)(mak4_kind(title, "NSAttributedString") ?
		                      MSG(id, title, "string") :
		                      title);
	CFMutableAttributedStringRef text =
		CFAttributedStringCreateMutable(NULL, 0);
	CFIndex len;

	if (!text)
		return NULL;
	CFAttributedStringReplaceString(text, CFRangeMake(0, 0),
	                                plain ? plain : CFSTR(""));
	if ((len = CFAttributedStringGetLength(text))) {
		CFAttributedStringSetAttribute(text, CFRangeMake(0, len),
		                               kCTFontAttributeName,
		                               (CFTypeRef)font);
		CFAttributedStringSetAttribute(text, CFRangeMake(0, len),
		                               COLOR, (CFTypeRef)color);
	}
	return text;
}

static int
fill(struct Mak4MenuEntry *entry, id item, id title, id font, id foreground,
     id highlight, double start, double height)
{
	CFMutableAttributedStringRef text = styled(title, font, foreground);
	CFIndex length;
	double width;
	CGFloat ascent, descent;

	if (!text)
		return 0;
	entry->item = (id)CFRetain(item);
	entry->source = title ? (id)CFRetain(title) : 0;
	entry->title = (id)CFStringCreateCopy(
		NULL, CFAttributedStringGetString(text));
	entry->line = CTLineCreateWithAttributedString(text);
	if ((length = CFAttributedStringGetLength(text)))
		CFAttributedStringSetAttribute(text, CFRangeMake(0, length),
		                               COLOR, (CFTypeRef)highlight);
	entry->highlightedLine = CTLineCreateWithAttributedString(text);
	CFRelease(text);
	if (!entry->line || !entry->highlightedLine)
		return 0;
	width = CTLineGetTypographicBounds(entry->line, &ascent, &descent,
	                                   NULL);
	/* Breeze menubaritem hint margins: six points on each side. */
	entry->rect = CGRectMake(start, 0, ceil(width) + 12, height);
	entry->ascent = ascent;
	entry->descent = descent;
	return 1;
}

/* Autoreleased, as ARC callers expect from a plain function. */
id
mak4_menu_model_create(id items, id (*source)(OBJ(NSMenuItem) item, int first),
                       id font, id foreground, id highlight, double start,
                       double height)
{
	id model, item;
	struct Mak4MenuModel *s;
	struct Mak4MenuEntry *entry;
	unsigned long i, n;
	int first;

	if (!modelclass && !(modelclass = createclass()))
		return 0;
	if (!(model = MSG(id, (id)modelclass, "alloc")))
		return 0;
	live++;
	if (!(model = MSG(id, model, "init")))
		return 0;
	MSG(id, model, "autorelease");
	s = data(model);
	n = mak4_count(items);
	if (n && !(s->entries = calloc(n, sizeof(*s->entries))))
		return 0;
	for (i = 0; i < n; i++) {
		item = mak4_at(items, i);
		if (MSG(BOOL, item, "isHidden"))
			continue;
		first = !s->count;
		entry = &s->entries[s->count++];
		if (!fill(entry, item, source(item, first), font, foreground,
		          highlight, start, height))
			return 0;
		start += entry->rect.size.width;
	}
	return model;
}

double
mak4_menu_model_end(OBJ(NSObject) model, double fallback)
{
	unsigned long count = mak4_menu_model_count(model);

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
