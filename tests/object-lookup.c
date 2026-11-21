#include <CoreFoundation/CoreFoundation.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <stdlib.h>

static unsigned strings, evaluations;
static CFMutableDictionaryRef dictionary;

static CFStringRef
string(CFAllocatorRef allocator, const char *text, CFStringEncoding encoding)
{
	++strings;
	return CFStringCreateWithCString(allocator, text, encoding);
}

#define CFStringCreateWithCString string
#include "../src/objc.h"
#undef CFStringCreateWithCString

#define CHECK(e) do { \
	if (!(e)) { \
		fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #e); \
		exit(1); \
	} \
} while (0)

static id
receiver(void)
{
	++evaluations;
	return (id)dictionary;
}

int
main(void)
{
	void *pool = objc_autoreleasePoolPush();
	char key[] = "window";
	unsigned i;

	dictionary = CFDictionaryCreateMutable(NULL, 0,
	    &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	CHECK(dictionary);
	CFDictionarySetValue(dictionary, CFSTR("window"), kCFBooleanTrue);
	CHECK(!mak4_get(nil, "window"));
	CHECK(!mak4_get((id)dictionary, "absent"));
	CHECK(mak4_get(receiver(), "window") == (id)kCFBooleanTrue);
	CHECK(evaluations == 1);
	for (i = 0; i < 1000; i++)
		CHECK(mak4_get((id)dictionary, "window") == (id)kCFBooleanTrue);
	CHECK(!strings);
	CHECK(mak4_get_string((id)dictionary, key) == (id)kCFBooleanTrue);
	CHECK(strings == 1);
	CHECK(!mak4_get_string(nil, key) && strings == 1);
	mak4_put((id)dictionary, "retained", (id)kCFBooleanFalse);
	CHECK(strings == 2);
	objc_autoreleasePoolPop(pool);
	CHECK(mak4_get((id)dictionary, "retained") == (id)kCFBooleanFalse);
	CFRelease(dictionary);
	puts("PASS: literal lookups allocate no strings, dynamic keys work, "
	    "receivers evaluate once and stored keys survive the pool");
	return 0;
}
