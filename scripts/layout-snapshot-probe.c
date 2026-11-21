#include <CoreFoundation/CoreFoundation.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "../src/panel/source-layout-state.h"

static double
seconds(void)
{
	struct timespec t;

	if (clock_gettime(CLOCK_MONOTONIC, &t))
		exit(1);
	return t.tv_sec + t.tv_nsec / 1e9;
}

static CFArrayRef
frames(void)
{
	CFMutableArrayRef result;
	CFDictionaryRef frame;
	CFNumberRef identity;
	int i;

	result = CFArrayCreateMutable(NULL, 16, &kCFTypeArrayCallBacks);
	if (!result)
		exit(1);
	for (i = 0; i < 16; i++) {
		identity = CFNumberCreate(NULL, kCFNumberIntType, &i);
		frame = mak4_layout_placement(identity, CFSTR("{{0,0},{48,48}}"),
		    kCFBooleanTrue, NULL, NULL, NULL, 1, 0);
		if (!frame)
			exit(1);
		CFArrayAppendValue(result, frame);
		CFRelease(frame);
		CFRelease(identity);
	}
	return result;
}

int
main(void)
{
	CFArrayRef a = frames(), b = frames();
	struct mak4_layout_snapshot *snapshot;
	double start, create, match;
	int i;

	start = seconds();
	for (i = 0; i < 100000; i++) {
		snapshot = mak4_layout_snapshot_create(a);
		if (!snapshot)
			return 1;
		mak4_layout_snapshot_free(snapshot);
	}
	create = seconds() - start;
	snapshot = mak4_layout_snapshot_create(a);
	start = seconds();
	for (i = 0; i < 100000; i++)
		if (!mak4_layout_snapshot_matches(snapshot, b))
			return 1;
	match = seconds() - start;
	mak4_layout_snapshot_free(snapshot);
	CFRelease(a);
	CFRelease(b);
	printf("100000 snapshots of 16 placements: create/free %.3f ms, "
	    "equal comparison %.3f ms\n", create * 1000, match * 1000);
	return 0;
}
