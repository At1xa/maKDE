#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <IOSurface/IOSurface.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "../objc.h"
#include "status-canvas.h"
#include "status-entry.h"
#include "status-order-key.h"

ptrdiff_t mak4_status_entry_offset;
static Class entryclass;
/* Includes superclass teardown, whose releases can reenter retirement. */
static unsigned long live;

id
mak4_status_entry_item(const struct Mak4StatusEntry *data)
{
	id item = objc_loadWeakRetained((id *)&data->item);

	return item ? MSG(id, item, "autorelease") : 0;
}

void
mak4_status_entry_set_item(struct Mak4StatusEntry *data, id item)
{
	objc_storeWeak((id *)&data->item, item);
}

void
mak4_status_entry_assign(void *field, id value)
{
	id *slot = field;

	if (value)
		CFRetain(value);
	if (*slot)
		CFRelease(*slot);
	*slot = value;
}

uint64_t
mak4_status_entry_sequence(id entry)
{
	struct Mak4StatusEntry *data = mak4_status_entry_data(entry);
	long window;

	if (!data->sequence) {
		window = data->original ? MSG(long, data->original,
		    "windowNumber") : 0;
		data->sequence = mak4_status_order_key(mak4_status_entry_item(data),
		    window > 0 ? (uint64_t)window : 0, data->identity);
	}
	return data->sequence;
}

static void
destroy(id entry, SEL selector)
{
	struct Mak4StatusEntry *s = mak4_status_entry_data(entry);
	struct objc_super super = {entry, objc_getClass("NSObject")};
	id *fields[] = {&s->original, &s->root, &s->scene, &s->placeholder,
	    &s->nativeParent, &s->nativeConstraints, &s->button, &s->host,
	    &s->container, &s->observers, &s->active, &s->buttonHeight,
	    &s->savedAppearance};
	size_t i;

	mak4_status_canvas_clear(&s->canvas);
	if (s->pixels)
		CFRelease(s->pixels);
	if (s->released)
		CFRelease(s->released);
	objc_storeWeak((id *)&s->item, 0);
	for (i = 0; i < sizeof(fields) / sizeof(*fields); i++)
		mak4_status_entry_assign(fields[i], 0);
	*s = (struct Mak4StatusEntry){0};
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
	unsigned int suffix = 0;
	uint8_t alignment;

	do {
		snprintf(name, sizeof(name), "MAK4StatusEntry_%p_%u",
		    (void *)&entryclass, suffix++);
	} while (objc_lookUpClass(name));
	type = objc_allocateClassPair(object, name, 0);
	if (!type)
		return Nil;
	for (alignment = 0; ((size_t)1 << alignment) < sizeof(void *); alignment++)
		;
	selector = sel_registerName("dealloc");
	method = class_getInstanceMethod(object, selector);
	if (!class_addIvar(type, "data", sizeof(struct Mak4StatusEntry),
	    alignment, "{Mak4StatusEntry=}") || !method ||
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

id
mak4_status_entry_create(void)
{
	id entry;

	if (!entryclass && !(entryclass = createclass()))
		return 0;
	entry = MSG(id, (id)entryclass, "alloc");
	if (!entry)
		return 0;
	live++;
	entry = MSG(id, entry, "init");
	if (!entry)
		return 0;
	mak4_status_entry_data(entry)->popupEdge = NAN;
	return MSG(id, entry, "autorelease");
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
