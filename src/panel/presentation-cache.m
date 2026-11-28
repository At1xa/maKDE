#import <AppKit/AppKit.h>
#include <math.h>
#include <stdint.h>
#include <string.h>
#include "presentation-cache.h"

struct mak4_task_counts mak4_task_count_items(NSArray *items) {
	struct mak4_task_counts c = {0};
	for (NSDictionary *item in items) {
		if ([item[@"bundleIdentifier"] isEqual:@"com.apple.finder"]) c.launcher = 1;
		else ++c.tasks;
	}
	return c;
}

int mak4_task_frames_match(const struct mak4_task_frames *f, const struct mak4_task_frame_key *k) {
	const struct mak4_task_frame_key *p = &f->key;
	return f->valid && p->theme == k->theme && p->state == k->state && p->top == k->top &&
	    p->width == k->width && p->height == k->height && p->scale == k->scale;
}

int mak4_task_frames_set(struct mak4_task_frames *f, const struct mak4_task_frame_key *k, CGImageRef normal, CGImageRef hover) {
	CGImageRef src[2] = {normal, hover};
	NSImage *imgs[2];
	NSSize size = NSMakeSize(k->width, k->height);
	if (!isfinite(k->width) || !isfinite(k->height) || k->width <= 0 || k->height <= 0 || (k->scale != 1 && k->scale != 2))
		return 0;
	@try {
		for (unsigned i = 0; i < 2; ++i) {
			NSImage *prev = (__bridge NSImage *)f->images[i];
			imgs[i] = (f->sources[i] == src[i] && (!src[i] || NSEqualSizes(prev.size, size))) ? prev
			    : (src[i] ? [[NSImage alloc] initWithCGImage:src[i] size:size] : nil);
			if (src[i] && !imgs[i]) return 0;
		}
	} @catch (NSException *e) { (void)e; return 0; }
	for (unsigned i = 0; i < 2; ++i) {
		if (imgs[i]) CFRetain((__bridge CFTypeRef)imgs[i]);
		if (f->images[i]) CFRelease(f->images[i]);
		f->images[i] = (__bridge CFTypeRef)imgs[i]; f->sources[i] = src[i];
	}
	f->key = *k; f->valid = 1;
	return 1;
}

NSImage *mak4_task_frames_image(const struct mak4_task_frames *f, int hover) { return (__bridge NSImage *)f->images[!!hover]; }

void mak4_task_frames_clear(struct mak4_task_frames *f) {
	for (unsigned i = 0; i < 2; ++i) if (f->images[i]) CFRelease(f->images[i]);
	memset(f, 0, sizeof(*f));
}

NSArray *mak4_task_button_array(NSArray *items, NSDictionary *buttons) {
	NSMutableArray *res = [NSMutableArray new];
	for (NSDictionary *item in items) { id b = buttons[item[@"id"]]; if (b) [res addObject:b]; }
	return [res copy];
}

NSString *mak4_panel_clock_label(struct mak4_clock_label *c, CFStringRef date, CFStringRef time) {
	date = date ?: CFSTR(""); time = time ?: CFSTR("");
	if (c->label && CFEqual(c->date, date) && CFEqual(c->time, time)) return (__bridge NSString *)c->label;
	NSString *label = [NSString stringWithFormat:@"%@ %@", (__bridge NSString *)date, (__bridge NSString *)time];
	CFRetain(date); CFRetain(time); CFRetain((__bridge CFStringRef)label);
	mak4_panel_clock_label_clear(c);
	c->date = date; c->time = time; c->label = (__bridge CFStringRef)label;
	return label;
}

void mak4_panel_clock_label_clear(struct mak4_clock_label *c) {
	if (c->date) CFRelease(c->date);
	if (c->time) CFRelease(c->time);
	if (c->label) CFRelease(c->label);
	memset(c, 0, sizeof(*c));
}
