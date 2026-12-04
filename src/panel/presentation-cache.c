#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdint.h>
#include <string.h>

#include "../objc.h"
#include "presentation-cache.h"

struct build_frames_ctx {
	const struct mak4_task_frames *frames;
	CGImageRef src[2];
	CGSize size;
	id imgs[2];
	int owned[2];
	int ok;
};

static void
build_frames(void *arg)
{
	struct build_frames_ctx *c = arg;
	unsigned i;
	id prev, raw;

	for (i = 0; i < 2; i++) {
		prev = (id)c->frames->images[i];
		if (c->frames->sources[i] == c->src[i] &&
		    (!c->src[i] ||
		     CGSizeEqualToSize(MSG(CGSize, prev, "size"), c->size))) {
			c->imgs[i] = prev;
			c->owned[i] = 0;
		} else if (c->src[i]) {
			raw = MSG(id, CLS("NSImage"), "alloc");
			c->imgs[i] = MSG2(id, raw,
			                  "initWithCGImage:size:", CGImageRef,
			                  c->src[i], CGSize, c->size);
			c->owned[i] = 1;
		} else {
			c->imgs[i] = nil;
			c->owned[i] = 0;
		}
		if (c->src[i] && !c->imgs[i])
			return;
	}
	c->ok = 1;
}

struct mak4_task_counts
mak4_task_count_items(id items)
{
	struct mak4_task_counts c = { 0, 0 };
	unsigned long i, n = mak4_count(items);
	id item, bid;

	for (i = 0; i < n; i++) {
		item = mak4_at(items, i);
		bid = mak4_get(item, "bundleIdentifier");
		if (mak4_kind(bid, "NSString") &&
		    !strcmp(MSG(const char *, bid, "UTF8String"),
		            "com.apple.finder"))
			c.launcher = 1;
		else
			c.tasks++;
	}
	return c;
}

int
mak4_task_frames_match(const struct mak4_task_frames *f,
                       const struct mak4_task_frame_key *k)
{
	const struct mak4_task_frame_key *p = &f->key;

	return f->valid && p->theme == k->theme && p->state == k->state &&
	       p->top == k->top && p->width == k->width &&
	       p->height == k->height && p->scale == k->scale;
}

int
mak4_task_frames_set(struct mak4_task_frames *f,
                     const struct mak4_task_frame_key *k, CGImageRef normal,
                     CGImageRef hover)
{
	struct build_frames_ctx ctx;
	unsigned i;

	if (!isfinite(k->width) || !isfinite(k->height) || k->width <= 0 ||
	    k->height <= 0 || (k->scale != 1 && k->scale != 2))
		return 0;
	memset(&ctx, 0, sizeof(ctx));
	ctx.frames = f;
	ctx.src[0] = normal;
	ctx.src[1] = hover;
	ctx.size = CGSizeMake(k->width, k->height);
	if (mak4_try(build_frames, &ctx) || !ctx.ok) {
		for (i = 0; i < 2; i++)
			if (ctx.owned[i] && ctx.imgs[i])
				CFRelease(ctx.imgs[i]);
		return 0;
	}
	for (i = 0; i < 2; i++) {
		if (ctx.imgs[i] && !ctx.owned[i])
			CFRetain(ctx.imgs[i]);
		if (f->images[i])
			CFRelease(f->images[i]);
		f->images[i] = (CFTypeRef)ctx.imgs[i];
		f->sources[i] = ctx.src[i];
	}
	f->key = *k;
	f->valid = 1;
	return 1;
}

id
mak4_task_frames_image(const struct mak4_task_frames *f, int hover)
{
	return (id)f->images[!!hover];
}

void
mak4_task_frames_clear(struct mak4_task_frames *f)
{
	unsigned i;

	for (i = 0; i < 2; i++)
		if (f->images[i])
			CFRelease(f->images[i]);
	memset(f, 0, sizeof(*f));
}

id
mak4_task_button_array(id items, id buttons)
{
	id res = MSG(id, CLS("NSMutableArray"), "array"), item, key, b, copy;
	unsigned long i, n = mak4_count(items);

	for (i = 0; i < n; i++) {
		item = mak4_at(items, i);
		key = mak4_get(item, "id");
		b = key ? MSG1(id, buttons, "objectForKey:", id, key) : nil;
		if (b)
			MSG1(void, res, "addObject:", id, b);
	}
	copy = MSG(id, res, "copy");
	return MSG(id, copy, "autorelease");
}

id
mak4_panel_clock_label(struct mak4_clock_label *c, CFStringRef date,
                       CFStringRef time)
{
	CFStringRef label;

	if (!date)
		date = CFSTR("");
	if (!time)
		time = CFSTR("");
	if (c->label && CFEqual(c->date, date) && CFEqual(c->time, time))
		return MSG(id, (id)CFRetain(c->label), "autorelease");
	label = CFStringCreateWithFormat(NULL, NULL, CFSTR("%@ %@"), date,
	                                 time);
	if (!label)
		return nil;
	CFRetain(date);
	CFRetain(time);
	mak4_panel_clock_label_clear(c);
	c->date = date;
	c->time = time;
	c->label = label;
	return MSG(id, (id)CFRetain(label), "autorelease");
}

void
mak4_panel_clock_label_clear(struct mak4_clock_label *c)
{
	if (c->date)
		CFRelease(c->date);
	if (c->time)
		CFRelease(c->time);
	if (c->label)
		CFRelease(c->label);
	memset(c, 0, sizeof(*c));
}
