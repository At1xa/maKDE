#include <CoreFoundation/CoreFoundation.h>
#include <stdio.h>
#include <stdlib.h>

static unsigned formats;

static CFStringRef
formatted(CFAllocatorRef allocator, CFNumberFormatterRef formatter,
    CFNumberType type, const void *value)
{
	++formats;
	return CFNumberFormatterCreateStringWithValue(allocator, formatter,
	    type, value);
}

#define CFNumberFormatterCreateStringWithValue formatted
#include "../src/panel/badge-text.c"
#undef CFNumberFormatterCreateStringWithValue

#define CHECK(x) do { \
        if (!(x)) { \
                fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); \
                exit(1); \
        } \
} while (0)

int
main(void)
{
	struct mak4_badge_text cache = {0}, other = {0};
	CFStringRef identifiers[] = {CFSTR("de_DE"), CFSTR("en_US"),
	    CFSTR("ar_EG")};
	long long numbers[] = {0, 7, 999, 1000, 9999};
	CFLocaleRef locale;
	CFNumberFormatterRef fresh, reused;
	CFStringRef expected, actual, label;
	CFMutableStringRef mutable;
	unsigned i, j, before;

	for (i = 0; i < 3; i++) {
		locale = CFLocaleCreate(NULL, identifiers[i]);
		fresh = CFNumberFormatterCreate(NULL, locale,
		    kCFNumberFormatterDecimalStyle);
		for (j = 0; j < 5; j++) {
			label = CFStringCreateWithFormat(NULL, NULL,
			    CFSTR("%lld"), numbers[j]);
			expected = CFNumberFormatterCreateStringWithValue(NULL,
			    fresh, kCFNumberLongLongType, &numbers[j]);
			actual = mak4_badge_text(&cache, label, locale);
			CHECK(actual && CFEqual(expected, actual));
			before = formats;
			CHECK(mak4_badge_text(&cache, label, locale) ==
			    actual);
			CHECK(formats == before);
			CFRelease(expected);
			CFRelease(label);
		}
		reused = cache.formatter;
		CHECK(mak4_badge_text(&cache, CFSTR("42"), locale));
		CHECK(cache.formatter == reused);
		CFRelease(fresh);
		CFRelease(locale);
	}
	CHECK(CFEqual(mak4_badge_text(&cache, CFSTR("10000"), NULL),
	    CFSTR("9,999+")));
	CHECK(CFEqual(mak4_badge_text(&cache, CFSTR("-2"), NULL),
	    CFSTR("—")));
	CHECK(CFEqual(mak4_badge_text(&cache, CFSTR("•"), NULL), CFSTR("•")));
	mutable = CFStringCreateMutableCopy(NULL, 0, CFSTR("7"));
	CHECK(mak4_badge_text(&cache, mutable, NULL));
	CFStringReplaceAll(mutable, CFSTR("8"));
	CHECK(CFEqual(mak4_badge_text(&cache, mutable, NULL), CFSTR("8")));
	CFRelease(mutable);
	CHECK(mak4_badge_text(&other, CFSTR("42"), NULL));
	mak4_badge_text_clear(&cache);
	CHECK(other.text && other.formatter);
	CHECK(!mak4_badge_text(&other, CFSTR(""), NULL));
	CHECK(!other.text && !other.label && !other.locale &&
	    !other.formatter);
	CHECK(!mak4_badge_text(&cache, NULL, NULL));
	mak4_badge_text_clear(&cache);
	mak4_badge_text_clear(&other);
	puts("PASS: localized badges, unchanged-text reuse, "
	    "mutation isolation, independent ownership and cleanup");
	return 0;
}
