#include <CoreFoundation/CoreFoundation.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdlib.h>

#include "../objc.h"
#include "background-layers.h"

struct saved { id layer, parent; unsigned index, order; };
static struct saved saved[5];
static unsigned order;

int mak4_background_detached(void) {
	for (unsigned i = 0; i < 5; i++) if (saved[i].layer && MSG(id, saved[i].layer, "superlayer")) return 0;
	return 1;
}

static void release(struct saved *s) {
	if (s->layer) CFRelease(s->layer);
	if (s->parent) CFRelease(s->parent);
	*s = (struct saved){0};
}

void mak4_background_detach(unsigned slot, void *object) {
	struct saved *s;
	id layer = object, parent;
	unsigned long index;
	if (slot >= 5) abort();
	s = &saved[slot];
	parent = MSG(id, layer, "superlayer");
	if (s->layer != layer) release(s);
	if (!parent) return;
	index = MSG1(unsigned long, MSG(id, parent, "sublayers"), "indexOfObjectIdenticalTo:", id, layer);
	release(s);
	s->layer = (id)CFRetain(layer); s->parent = (id)CFRetain(parent);
	s->index = (unsigned)index; s->order = ++order;
	MSG(void, layer, "removeFromSuperlayer");
}

void mak4_background_restore(void) {
	for (;;) {
		struct saved *last = NULL;
		for (unsigned i = 0; i < 5; i++)
			if (saved[i].layer && (!last || saved[i].order > last->order)) last = &saved[i];
		if (!last) break;
		if (!MSG(id, last->layer, "superlayer")) {
			unsigned count = (unsigned)MSG(unsigned long, MSG(id, last->parent, "sublayers"), "count");
			MSG2(void, last->parent, "insertSublayer:atIndex:", id, last->layer, unsigned, last->index < count ? last->index : count);
		}
		release(last);
	}
	order = 0;
}
