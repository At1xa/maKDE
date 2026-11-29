#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdlib.h>

#include "../objc.h"
#include "background-layers.h"

#define MID(o, s) MSG(id, (o), (s))
#define MV(o, s) MSG(void, (o), (s))
#define MV1(o, s, T, a) MSG1(void, (o), (s), T, (a))
#define MV2(o, s, T1, a, T2, b) MSG2(void, (o), (s), T1, (a), T2, (b))

static struct saved {
	id l, p;
	unsigned idx, ord;
} sv[5];
static unsigned seq;

static void
rel(struct saved *s)
{
	if (s->l)
		CFRelease(s->l);
	if (s->p)
		CFRelease(s->p);
	*s = (struct saved){ 0 };
}

int
mak4_background_detached(void)
{
	unsigned i;

	for (i = 0; i < 5; i++)
		if (sv[i].l && MID(sv[i].l, "superlayer"))
			return 0;
	return 1;
}

void
mak4_background_detach(unsigned slot, void *obj)
{
	struct saved *s;
	id l = obj, p;
	unsigned long idx;

	if (slot >= 5)
		abort();
	s = &sv[slot];
	if (!(p = MID(l, "superlayer"))) {
		if (s->l != l)
			rel(s);
		return;
	}
	idx = MSG1(unsigned long, MID(p, "sublayers"),
	           "indexOfObjectIdenticalTo:", id, l);
	rel(s);
	s->l = (id)CFRetain(l);
	s->p = (id)CFRetain(p);
	s->idx = (unsigned)idx;
	s->ord = ++seq;
	MV(l, "removeFromSuperlayer");
}

void
mak4_background_restore(void)
{
	unsigned i, n;

	for (;;) {
		struct saved *last = NULL;

		for (i = 0; i < 5; i++)
			if (sv[i].l && (!last || sv[i].ord > last->ord))
				last = &sv[i];
		if (!last)
			break;
		if (!MID(last->l, "superlayer")) {
			n = (unsigned)mak4_count(MID(last->p, "sublayers"));
			MV2(last->p, "insertSublayer:atIndex:", id, last->l,
			    unsigned, last->idx < n ? last->idx : n);
		}
		rel(last);
	}
	seq = 0;
}

static void
strip(id l, int del)
{
	id sub, cp, m;
	unsigned long i, n;

	if (!l)
		return;
	sub = MID(l, "sublayers");
	cp = sub ? MID(sub, "copy") : nil;
	MV1(l, "setSublayers:", id, nil);
	if (cp) {
		for (i = 0, n = mak4_count(cp); i < n; i++)
			strip(mak4_at(cp, i), 1);
		MV(cp, "release");
	}
	if ((m = MID(l, "mask"))) {
		strip(m, 1);
		MV1(l, "setMask:", id, nil);
	}
	MV1(l, "setFilters:", id, nil);
	MV1(l, "setBackgroundFilters:", id, nil);
	if (del)
		MV1(l, "setDelegate:", id, nil);
}

void
mak4_background_dispose_sublayers(void *obj)
{
	if (!obj)
		return;
	strip(obj, 0);
	MV1(obj, "setFrame:", CGRect, CGRectZero);
}

int
mak4_background_sublayers_empty(void *obj)
{
	id l = obj;

	return l && !mak4_count(MID(l, "sublayers")) && !MID(l, "mask") &&
	       CGRectEqualToRect(MSG(CGRect, l, "frame"), CGRectZero);
}
