#include <CoreFoundation/CoreFoundation.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include "source-layout-state.h"

struct field { CFTypeRef key, value; };
struct frame { CFIndex count; size_t first; };
struct mak4_layout_snapshot { CFIndex count; size_t field_count; struct frame *frames; struct field *fields; };

CFDictionaryRef mak4_layout_placement(CFTypeRef window, CFTypeRef frame, CFTypeRef scale,
    CFTypeRef spacing, CFTypeRef popup, CFTypeRef cell, int visible, int drawn) {
	const void *keys[8] = {CFSTR("window"), CFSTR("frame"), CFSTR("visible"), CFSTR("scale")};
	const void *vals[8] = {window, frame, visible ? kCFBooleanTrue : kCFBooleanFalse, scale};
	CFIndex n = 4;
	if (spacing) { keys[n] = CFSTR("popupSpacing"); vals[n++] = spacing; }
	if (popup) { keys[n] = CFSTR("popup"); vals[n++] = popup; }
	if (cell) { keys[n] = CFSTR("cell"); vals[n++] = cell; }
	if (drawn || !visible) { keys[n] = CFSTR("drawn"); vals[n++] = drawn ? kCFBooleanTrue : kCFBooleanFalse; }
	return CFDictionaryCreate(NULL, keys, vals, n, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
}

int mak4_layout_has_window(CFArrayRef placements, CFTypeRef window) {
	for (CFIndex i = 0, n = CFArrayGetCount(placements); i < n; i++) {
		CFTypeRef v = CFDictionaryGetValue(CFArrayGetValueAtIndex(placements, i), CFSTR("window"));
		if (v && CFEqual(v, window)) return 1;
	}
	return 0;
}

static void copy_field(const void *key, const void *value, void *ctx) {
	struct mak4_layout_snapshot *s = ctx;
	struct field *f = &s->fields[s->field_count++];
	f->key = CFRetain(key); f->value = CFRetain(value);
}

struct mak4_layout_snapshot *mak4_layout_snapshot_create(CFArrayRef frames) {
	struct mak4_layout_snapshot *s;
	CFIndex i, count = CFArrayGetCount(frames);
	size_t fields = 0, n, bytes;
	if ((size_t)count > (SIZE_MAX - sizeof(*s)) / sizeof(struct frame)) return NULL;
	bytes = sizeof(*s) + (size_t)count * sizeof(struct frame);
	for (i = 0; i < count; i++) {
		n = (size_t)CFDictionaryGetCount(CFArrayGetValueAtIndex(frames, i));
		if (n > SIZE_MAX - fields) return NULL;
		fields += n;
	}
	if (fields > (SIZE_MAX - bytes) / sizeof(struct field) || !(s = calloc(1, bytes + fields * sizeof(struct field))))
		return NULL;
	s->count = count; s->frames = (struct frame *)(s + 1); s->fields = (struct field *)(s->frames + count);
	for (i = 0; i < count; i++) {
		CFDictionaryRef frame = CFArrayGetValueAtIndex(frames, i);
		s->frames[i].count = CFDictionaryGetCount(frame);
		s->frames[i].first = s->field_count;
		CFDictionaryApplyFunction(frame, copy_field, s);
	}
	return s;
}

int mak4_layout_snapshot_matches(const struct mak4_layout_snapshot *s, CFArrayRef frames) {
	if (!s || !frames || s->count != CFArrayGetCount(frames)) return 0;
	for (CFIndex i = 0; i < s->count; i++) {
		CFDictionaryRef frame = CFArrayGetValueAtIndex(frames, i);
		const struct field *f;
		if (s->frames[i].count != CFDictionaryGetCount(frame)) return 0;
		f = s->fields + s->frames[i].first;
		for (CFIndex j = 0; j < s->frames[i].count; j++) {
			CFTypeRef v = CFDictionaryGetValue(frame, f[j].key);
			if (v != f[j].value && (!v || !CFEqual(v, f[j].value))) return 0;
		}
	}
	return 1;
}

void mak4_layout_snapshot_free(struct mak4_layout_snapshot *s) {
	if (!s) return;
	for (size_t n = 0; n < s->field_count; n++) { CFRelease(s->fields[n].key); CFRelease(s->fields[n].value); }
	free(s);
}
