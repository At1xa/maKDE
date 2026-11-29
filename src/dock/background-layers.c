#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdlib.h>

#include "../objc.h"
#include "background-layers.h"

struct saved {
	id layer, parent;
	unsigned index, order;
};
static struct saved saved[5];
static unsigned order;

int
mak4_background_detached(void)
{
	unsigned i;

	for (i = 0; i < 5; i++)
		if (saved[i].layer && MSG(id, saved[i].layer, "superlayer"))
			return 0;
	return 1;
}

static void
release(struct saved *s)
{
	if (s->layer)
		CFRelease(s->layer);
	if (s->parent)
		CFRelease(s->parent);
	*s = (struct saved){ 0 };
}

void
mak4_background_detach(unsigned slot, void *object)
{
	struct saved *s;
	id layer = object, parent, children;
	unsigned long index;

	if (slot >= 5)
		abort();
	s = &saved[slot];
	parent = MSG(id, layer, "superlayer");
	if (s->layer != layer)
		release(s);
	if (!parent)
		return;
	children = MSG(id, parent, "sublayers");
	index = MSG1(unsigned long, children, "indexOfObjectIdenticalTo:", id,
	             layer);
	release(s);
	s->layer = (id)CFRetain(layer);
	s->parent = (id)CFRetain(parent);
	s->index = (unsigned)index;
	s->order = ++order;
	MSG(void, layer, "removeFromSuperlayer");
}

void
mak4_background_restore(void)
{
	unsigned i, count;

	for (;;) {
		struct saved *last = NULL;
		id children;

		for (i = 0; i < 5; i++)
			if (saved[i].layer &&
			    (!last || saved[i].order > last->order))
				last = &saved[i];
		if (!last)
			break;
		if (!MSG(id, last->layer, "superlayer")) {
			children = MSG(id, last->parent, "sublayers");
			count = (unsigned)MSG(unsigned long, children,
			                      "count");
			MSG2(void, last->parent, "insertSublayer:atIndex:", id,
			     last->layer, unsigned,
			     last->index < count ? last->index : count);
		}
		release(last);
	}
	order = 0;
}

static void
strip_layer_tree(id layer, int clear_delegate)
{
	id sublayers, copy, mask;
	unsigned long i, count;

	if (!layer)
		return;
	sublayers = MSG(id, layer, "sublayers");
	copy = sublayers ? MSG(id, sublayers, "copy") : nil;
	MSG1(void, layer, "setSublayers:", id, nil);
	if (copy) {
		count = mak4_count(copy);
		for (i = 0; i < count; i++)
			strip_layer_tree(mak4_at(copy, i), 1);
		MSG(void, copy, "release");
	}
	mask = MSG(id, layer, "mask");
	if (mask) {
		strip_layer_tree(mask, 1);
		MSG1(void, layer, "setMask:", id, nil);
	}
	MSG1(void, layer, "setFilters:", id, nil);
	MSG1(void, layer, "setBackgroundFilters:", id, nil);
	if (clear_delegate)
		MSG1(void, layer, "setDelegate:", id, nil);
}

void
mak4_background_dispose_sublayers(void *object)
{
	id layer = object;

	if (!layer)
		return;
	strip_layer_tree(layer, 0);
	MSG1(void, layer, "setFrame:", CGRect, CGRectZero);
}

int
mak4_background_sublayers_empty(void *object)
{
	id layer = object;

	if (!layer)
		return 0;
	if (mak4_count(MSG(id, layer, "sublayers")) != 0)
		return 0;
	if (MSG(id, layer, "mask") != nil)
		return 0;
	return CGRectEqualToRect(MSG(CGRect, layer, "frame"), CGRectZero);
}
