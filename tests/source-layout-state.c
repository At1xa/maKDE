#include <CoreFoundation/CoreFoundation.h>
#include <stdio.h>
#include <stdlib.h>

static unsigned allocations;
static int refuse;

static void *
allocate(size_t count, size_t size)
{
	++allocations;
	return refuse ? NULL : calloc(count, size);
}

#define calloc allocate
#include "../src/panel/source-layout-state.c"
#undef calloc

#define CHECK(e) do { \
        if (!(e)) { \
                fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #e); \
                exit(1); \
        } \
} while (0)

int
main(void)
{
	CFMutableDictionaryRef frame;
	CFArrayRef frames, empty;
	struct mak4_layout_snapshot *snapshot, *retry;
	const void *items[1];

	frame = CFDictionaryCreateMutable(NULL, 0,
	    &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	CFDictionarySetValue(frame, CFSTR("window"), CFSTR("wide identity"));
	CFDictionarySetValue(frame, CFSTR("metadata"), CFSTR("original"));
	items[0] = frame;
	frames = CFArrayCreate(NULL, items, 1, &kCFTypeArrayCallBacks);
	snapshot = mak4_layout_snapshot_create(frames);
	CHECK(snapshot && allocations == 1);
	CHECK(mak4_layout_snapshot_matches(snapshot, frames));
	CFDictionarySetValue(frame, CFSTR("metadata"), CFSTR("changed"));
	CHECK(!mak4_layout_snapshot_matches(snapshot, frames));
	refuse = 1;
	CHECK(!mak4_layout_snapshot_create(frames));
	CFDictionarySetValue(frame, CFSTR("metadata"), CFSTR("original"));
	CHECK(mak4_layout_snapshot_matches(snapshot, frames));
	refuse = 0;
	retry = mak4_layout_snapshot_create(frames);
	CHECK(retry && mak4_layout_snapshot_matches(retry, frames));
	CFRelease(frames);
	CFRelease(frame);
	mak4_layout_snapshot_free(snapshot);
	mak4_layout_snapshot_free(retry);
	empty = CFArrayCreate(NULL, NULL, 0, &kCFTypeArrayCallBacks);
	snapshot = mak4_layout_snapshot_create(empty);
	CHECK(snapshot && mak4_layout_snapshot_matches(snapshot, empty));
	CFRelease(empty);
	mak4_layout_snapshot_free(snapshot);
	mak4_layout_snapshot_free(NULL);
	puts("PASS: one-allocation C snapshots, mutation isolation, "
	    "allocation failure/recovery and empty layouts");
	return 0;
}
