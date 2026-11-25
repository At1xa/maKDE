#include <CoreFoundation/CoreFoundation.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

#include "source-layout-state.h"

struct field { CFTypeRef key, value; };
struct frame { CFIndex count; size_t first; };
struct mak4_layout_snapshot {
	CFIndex count;
	size_t field_count;
	struct frame *frames;
	struct field *fields;
};

CFDictionaryRef
mak4_layout_placement(CFTypeRef window, CFTypeRef frame, CFTypeRef scale,
    CFTypeRef spacing, CFTypeRef popup, CFTypeRef cell, int visible, int drawn)
{
	const void *keys[8] = {CFSTR("window"), CFSTR("frame"), CFSTR("visible"), CFSTR("scale")};
	const void *values[8] = {window, frame, visible ? kCFBooleanTrue : kCFBooleanFalse, scale};
	CFIndex count = 4;

	if (spacing) { keys[count] = CFSTR("popupSpacing"); values[count++] = spacing; }
	if (popup) { keys[count] = CFSTR("popup"); values[count++] = popup; }
	if (cell) { keys[count] = CFSTR("cell"); values[count++] = cell; }
	if (drawn || !visible) {
		keys[count] = CFSTR("drawn");
		values[count++] = drawn ? kCFBooleanTrue : kCFBooleanFalse;
	}
	return CFDictionaryCreate(NULL, keys, values, count,
	    &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
}

int
mak4_layout_has_window(CFArrayRef placements, CFTypeRef window)
{
	CFIndex i, count = CFArrayGetCount(placements);
	for (i = 0; i < count; i++) {
		CFTypeRef value = CFDictionaryGetValue(CFArrayGetValueAtIndex(placements, i),
		    CFSTR("window"));
		if (value && CFEqual(value, window)) return 1;
	}
	return 0;
}

static void
copy_field(const void *key, const void *value, void *context)
{
	struct mak4_layout_snapshot *snapshot = context;
	struct field *field = &snapshot->fields[snapshot->field_count++];
	field->key = CFRetain(key);
	field->value = CFRetain(value);
}

struct mak4_layout_snapshot *
mak4_layout_snapshot_create(CFArrayRef frames)
{
	struct mak4_layout_snapshot *snapshot;
	CFIndex i, count = CFArrayGetCount(frames);
	size_t fields = 0, n, bytes;

	if ((size_t)count > (SIZE_MAX - sizeof(*snapshot)) / sizeof(struct frame))
		return NULL;
	bytes = sizeof(*snapshot) + (size_t)count * sizeof(struct frame);
	for (i = 0; i < count; i++) {
		n = (size_t)CFDictionaryGetCount(CFArrayGetValueAtIndex(frames, i));
		if (n > SIZE_MAX - fields) return NULL;
		fields += n;
	}
	if (fields > (SIZE_MAX - bytes) / sizeof(struct field) ||
	    !(snapshot = calloc(1, bytes + fields * sizeof(struct field))))
		return NULL;
	snapshot->count = count;
	snapshot->frames = (struct frame *)(snapshot + 1);
	snapshot->fields = (struct field *)(snapshot->frames + count);
	for (i = 0; i < count; i++) {
		CFDictionaryRef frame = CFArrayGetValueAtIndex(frames, i);
		snapshot->frames[i].count = CFDictionaryGetCount(frame);
		snapshot->frames[i].first = snapshot->field_count;
		CFDictionaryApplyFunction(frame, copy_field, snapshot);
	}
	return snapshot;
}

int
mak4_layout_snapshot_matches(const struct mak4_layout_snapshot *snapshot, CFArrayRef frames)
{
	CFIndex i, j;
	if (!snapshot || !frames || snapshot->count != CFArrayGetCount(frames)) return 0;
	for (i = 0; i < snapshot->count; i++) {
		CFDictionaryRef frame = CFArrayGetValueAtIndex(frames, i);
		const struct field *field;
		if (snapshot->frames[i].count != CFDictionaryGetCount(frame)) return 0;
		field = snapshot->fields + snapshot->frames[i].first;
		for (j = 0; j < snapshot->frames[i].count; j++) {
			CFTypeRef value = CFDictionaryGetValue(frame, field[j].key);
			if (value != field[j].value && (!value || !CFEqual(value, field[j].value)))
				return 0;
		}
	}
	return 1;
}

void
mak4_layout_snapshot_free(struct mak4_layout_snapshot *snapshot)
{
	if (!snapshot) return;
	for (size_t n = 0; n < snapshot->field_count; n++) {
		CFRelease(snapshot->fields[n].key);
		CFRelease(snapshot->fields[n].value);
	}
	free(snapshot);
}
