#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <limits.h>
#include <math.h>
#include <objc/message.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "../objc-hook.h"
#include "../objc.h"
#include "fade-sources.h"
#include "window-query.h"

#define FADE_RETRY_MAX 4

struct fade_window {
	uint32_t window;
	pid_t pid;
};

struct fade_sources {
	struct fade_window *declared, *accepted;
	size_t declared_count, accepted_count;
	int retry, pending;
};

static struct runtime_class fade_sources_type;

static inline struct fade_sources *
fade_sources_data(id sources)
{
	return mkd_class_data(sources, fade_sources_type.offset);
}

static void
fade_sources_dealloc(id self, SEL cmd)
{
	struct fade_sources *s = fade_sources_data(self);

	free(s->declared);
	free(s->accepted);
	MSUPER(void, self, CLS("NSObject"), cmd);
}

static uint32_t
positive_id(id value, uint32_t limit)
{
	double number;

	if (!mkd_kind(value, "NSNumber"))
		return 0;
	number = mkd_double(value);
	if (!(number > 0 && number <= limit) || floor(number) != number)
		return 0;
	return (uint32_t)number;
}

static int
compare_window(const void *a, const void *b)
{
	const struct fade_window *left = a, *right = b;

	return (left->window > right->window) - (left->window < right->window);
}

static uint32_t
hosted_window(id item)
{
	id raster;

	if (!mkd_kind(item, "NSDictionary"))
		return 0;
	raster = mkd_get(item, "raster");
	if (raster && (!mkd_kind(raster, "NSNumber") || mkd_flag(raster)))
		return 0;
	if (!positive_id(mkd_get(item, "context"), UINT32_MAX))
		return 0;
	return positive_id(mkd_get(item, "window"), UINT32_MAX);
}

static size_t
unique_windows(struct fade_window *items, size_t count)
{
	size_t i, next, used = 0;

	if (count < 2)
		return count;
	qsort(items, count, sizeof(*items), compare_window);
	for (i = 0; i < count; i = next) {
		int conflict = 0;

		for (next = i + 1;
		     next < count && items[next].window == items[i].window;
		     next++)
			if (items[next].pid != items[i].pid)
				conflict = 1;
		if (!conflict)
			items[used++] = items[i];
	}
	return used;
}

static int
collect_windows(id groups, struct fade_window **items, size_t *count)
{
	id keys = MID(groups, "allKeys");
	size_t i, j, capacity = 0, used = 0, n = mkd_count(keys);

	for (i = 0; i < n; i++) {
		id key = mkd_at(keys, i),
		   group = MSG1(id, groups, "objectForKey:", id, key);
		pid_t pid = (pid_t)positive_id(key, INT_MAX);
		size_t length;

		if (!pid || !mkd_kind(group, "NSArray"))
			continue;
		length = mkd_count(group);
		for (j = 0; j < length; j++) {
			uint32_t window = hosted_window(mkd_at(group, j));

			if (!window)
				continue;
			if (used == capacity) {
				struct fade_window *grown;

				capacity = capacity ? capacity * 2 : 16;
				if (capacity > SIZE_MAX / sizeof(**items))
					return 0;
				grown = realloc(*items,
				                capacity * sizeof(**items));
				if (!grown)
					return 0;
				*items = grown;
			}
			(*items)[used++] = (struct fade_window){ window, pid };
		}
	}
	*count = unique_windows(*items, used);
	return 1;
}

static CFArrayRef
window_snapshot(const struct fade_window *items, size_t count)
{
	uint32_t stack[32], *wids = stack;
	CFArrayRef snapshot;
	size_t i;

	if (count > sizeof(stack) / sizeof(*stack) &&
	    !(wids = malloc(count * sizeof(*wids))))
		return NULL;
	for (i = 0; i < count; i++)
		wids[i] = items[i].window;
	snapshot = mkd_window_descriptions_u32(wids, count);
	if (wids != stack)
		free(wids);
	return snapshot;
}

static size_t
verify_owners(struct fade_window *items, size_t count, CFArrayRef snapshot,
              struct fade_window *accepted, int *retry)
{
	CFIndex i, n = CFArrayGetCount(snapshot);
	size_t j, used = 0;

	for (i = 0; i < n; i++) {
		id info = (id)CFArrayGetValueAtIndex(snapshot, i);
		struct fade_window key, *match;
		pid_t pid;

		key.window = positive_id(mkd_get_key(info, kCGWindowNumber),
		                         UINT32_MAX);
		match = bsearch(&key, items, count, sizeof(*items),
		                compare_window);
		if (!match)
			continue;
		pid = (pid_t)positive_id(mkd_get_key(info, kCGWindowOwnerPID),
		                         INT_MAX);
		if (pid)
			accepted[match - items] =
				(struct fade_window){ key.window, pid };
	}
	for (j = 0; j < count; j++) {
		if (!accepted[j].pid)
			*retry = 1;
		else if (accepted[j].pid == items[j].pid)
			accepted[used++] = items[j];
	}
	return used;
}

/* A failed query can keep a previously verified pair, never add one. */
static size_t
retain_verified(const struct fade_sources *state, struct fade_window *items,
                size_t count, struct fade_window *accepted)
{
	size_t i, j = 0, used = 0;

	for (i = 0; i < count && j < state->accepted_count; i++) {
		while (j < state->accepted_count &&
		       state->accepted[j].window < items[i].window)
			j++;
		if (j < state->accepted_count &&
		    state->accepted[j].window == items[i].window &&
		    state->accepted[j].pid == items[i].pid)
			accepted[used++] = items[i];
	}
	return used;
}

id
mkd_fade_sources_create(void)
{
	static const struct mkd_method_desc methods[] = {
		{ "dealloc", (IMP)fade_sources_dealloc, NULL }
	};
	Class type = mkd_define_runtime_class(
		&fade_sources_type, "NSObject", "MKDFadeSources",
		sizeof(struct fade_sources), methods, 1);

	return type ? mkd_ar(MID(MID((id)type, "alloc"), "init")) : nil;
}

void
mkd_fade_sources_set_pending(id sources, int pending)
{
	if (sources)
		fade_sources_data(sources)->pending = pending != 0;
}

int
mkd_fade_sources_update(id sources, id groups)
{
	struct fade_sources *state;
	struct fade_window *items = NULL, *accepted = NULL;
	size_t count = 0, used = 0, i;
	int same, retry = 0, snap_failed = 0;

	if (!sources)
		return 0;
	state = fade_sources_data(sources);
	if (!collect_windows(groups, &items, &count))
		goto failed;
	same = count == state->declared_count &&
	       (!count ||
	        !memcmp(items, state->declared, count * sizeof(*items)));
	if (same && state->retry <= 0) {
		free(items);
		return state->pending;
	}
	if (count) {
		CFArrayRef snapshot;

		accepted = calloc(count, sizeof(*accepted));
		if (!accepted)
			goto failed;
		snapshot = window_snapshot(items, count);
		if (snapshot) {
			used = verify_owners(items, count, snapshot, accepted,
			                     &retry);
			CFRelease(snapshot);
		} else {
			snap_failed = 1;
			used = retain_verified(state, items, count, accepted);
		}
	}
	if (used != state->accepted_count)
		state->pending = 1;
	for (i = 0; !state->pending && i < used; i++)
		if (accepted[i].window != state->accepted[i].window)
			state->pending = 1;
	free(state->declared);
	free(state->accepted);
	state->declared = items;
	state->declared_count = count;
	state->accepted = accepted;
	state->accepted_count = used;
	if (snap_failed)
		state->retry = FADE_RETRY_MAX;
	else if (retry)
		state->retry = same ? state->retry - 1 : FADE_RETRY_MAX;
	else
		state->retry = 0;
	return state->pending;
failed:
	free(items);
	state->retry = FADE_RETRY_MAX;
	return state->pending;
}

id
mkd_fade_sources_windows(id sources, uint64_t space)
{
	struct fade_sources *state;
	CFMutableStringRef message;
	size_t i;

	if (!sources || !(message = CFStringCreateMutable(NULL, 0)))
		return nil;
	state = fade_sources_data(sources);
	for (i = 0; space && i < state->accepted_count; i++)
		CFStringAppendFormat(message, NULL, CFSTR("%u %llu\n"),
		                     state->accepted[i].window,
		                     (unsigned long long)space);
	return mkd_ar((id)message);
}
