#include <CoreFoundation/CoreFoundation.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <time.h>

#include "../src/objc.h"

int
main(void)
{
	const void *keys[] = {CFSTR("window")};
	const void *values[] = {kCFBooleanTrue};
	CFDictionaryRef dictionary;
	struct timespec start, end;
	void *pool;
	int i, j;
	double elapsed;

	dictionary = CFDictionaryCreate(NULL, keys, values, 1,
	    &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	if (!dictionary || clock_gettime(CLOCK_MONOTONIC, &start))
		return 1;
	for (i = 0; i < 10000; i++) {
		pool = objc_autoreleasePoolPush();
		for (j = 0; j < 100; j++)
			if (mak4_get((id)dictionary, "window") != (id)kCFBooleanTrue)
				return 1;
		objc_autoreleasePoolPop(pool);
	}
	if (clock_gettime(CLOCK_MONOTONIC, &end))
		return 1;
	elapsed = end.tv_sec - start.tv_sec +
	    (end.tv_nsec - start.tv_nsec) / 1e9;
	CFRelease(dictionary);
	printf("1000000 literal-key lookups: %.3f ms\n", elapsed * 1000);
	return 0;
}
