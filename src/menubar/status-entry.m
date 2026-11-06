#import <AppKit/AppKit.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "status-canvas.h"
#include "status-entry.h"
#include "status-order-key.h"

ptrdiff_t mak4_status_entry_offset;
static Class entryclass;
/* Includes superclass teardown, whose releases can reenter retirement. */
static unsigned long live;

uint64_t
mak4_status_entry_sequence(NSObject *entry)
{
	struct Mak4StatusEntry *data = mak4_status_entry_data(entry);
	NSInteger window;

	if (!data->sequence) {
		window = data->original.windowNumber;
		data->sequence = mak4_status_order_key((__bridge void *)data->item,
		    window > 0 ? (uint32_t)window : 0, data->identity);
	}
	return data->sequence;
}

static void
destroy(__unsafe_unretained id entry, SEL selector)
{
	struct Mak4StatusEntry *s;
	struct objc_super super = {entry, NSObject.class};

	s = mak4_status_entry_data(entry);
	mak4_status_canvas_clear(&s->canvas);
	if (s->pixels)
		CFRelease(s->pixels);
	*s = (struct Mak4StatusEntry){0};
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
	unsigned int suffix = 0;
	uint8_t alignment;

	do {
		snprintf(name, sizeof(name), "MAK4StatusEntry_%p_%u",
		    (void *)&entryclass, suffix++);
	} while (objc_lookUpClass(name));
	type = objc_allocateClassPair(NSObject.class, name, 0);
	if (!type)
		return Nil;
	for (alignment = 0; ((size_t)1 << alignment) < sizeof(void *); alignment++)
		;
	selector = sel_registerName("dealloc");
	method = class_getInstanceMethod(NSObject.class, selector);
	if (!class_addIvar(type, "data", sizeof(struct Mak4StatusEntry),
	    alignment, @encode(struct Mak4StatusEntry)) || !method ||
	    !class_addMethod(type, selector, (IMP)destroy,
	    method_getTypeEncoding(method))) {
		objc_disposeClassPair(type);
		return Nil;
	}
	objc_registerClassPair(type);
	mak4_status_entry_offset =
	    ivar_getOffset(class_getInstanceVariable(type, "data"));
	return type;
}

NSObject *
mak4_status_entry_create(void)
{
	NSObject *entry;

	if (!entryclass && !(entryclass = createclass()))
		return nil;
	entry = [entryclass alloc];
	if (!entry)
		return nil;
	live++;
	entry = [entry init];
	if (entry)
		mak4_status_entry_data(entry)->popupEdge = NAN;
	return entry;
}

int
mak4_status_entry_clear(void)
{
	if (live)
		return 0;
	if (entryclass)
		objc_disposeClassPair(entryclass);
	entryclass = Nil;
	mak4_status_entry_offset = 0;
	return 1;
}
