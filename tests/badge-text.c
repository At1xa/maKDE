#include "helpers.h"
#include <CoreFoundation/CoreFoundation.h>

static unsigned formats;
static CFStringRef formatted(CFAllocatorRef a, CFNumberFormatterRef f, CFNumberType t, const void *v) {
	++formats; return CFNumberFormatterCreateStringWithValue(a, f, t, v);
}
#define CFNumberFormatterCreateStringWithValue formatted
#include "../src/panel/badge-text.c"
#undef CFNumberFormatterCreateStringWithValue

int main(void) {
	struct mak4_badge_text cache = {0}, other = {0};
	CFStringRef ids[] = {CFSTR("de_DE"), CFSTR("en_US"), CFSTR("ar_EG")};
	long long numbers[] = {0, 7, 999, 1000, 9999};
	CFMutableStringRef mut;

	for (unsigned i = 0; i < 3; i++) {
		CFLocaleRef locale = CFLocaleCreate(NULL, ids[i]);
		CFNumberFormatterRef fresh = CFNumberFormatterCreate(NULL, locale, kCFNumberFormatterDecimalStyle), reused;
		for (unsigned j = 0; j < 5; j++) {
			CFStringRef label = CFStringCreateWithFormat(NULL, NULL, CFSTR("%lld"), numbers[j]);
			CFStringRef exp = CFNumberFormatterCreateStringWithValue(NULL, fresh, kCFNumberLongLongType, &numbers[j]);
			CFStringRef act = mak4_badge_text(&cache, label, locale);
			unsigned before = formats;
			CHECK(act && CFEqual(exp, act) && mak4_badge_text(&cache, label, locale) == act && formats == before);
			CFRelease(exp); CFRelease(label);
		}
		reused = cache.formatter;
		CHECK(mak4_badge_text(&cache, CFSTR("42"), locale) && cache.formatter == reused);
		CFRelease(fresh); CFRelease(locale);
	}
	CHECK(CFEqual(mak4_badge_text(&cache, CFSTR("10000"), NULL), CFSTR("9,999+")) &&
	    CFEqual(mak4_badge_text(&cache, CFSTR("-2"), NULL), CFSTR("—")) &&
	    CFEqual(mak4_badge_text(&cache, CFSTR("•"), NULL), CFSTR("•")));
	mut = CFStringCreateMutableCopy(NULL, 0, CFSTR("7"));
	CHECK(mak4_badge_text(&cache, mut, NULL));
	CFStringReplaceAll(mut, CFSTR("8"));
	CHECK(CFEqual(mak4_badge_text(&cache, mut, NULL), CFSTR("8")));
	CFRelease(mut);
	CHECK(mak4_badge_text(&other, CFSTR("42"), NULL));
	mak4_badge_text_clear(&cache);
	CHECK(other.text && other.formatter && !mak4_badge_text(&other, CFSTR(""), NULL) &&
	    !other.text && !other.label && !other.locale && !other.formatter && !mak4_badge_text(&cache, NULL, NULL));
	mak4_badge_text_clear(&cache); mak4_badge_text_clear(&other);
	puts("PASS: localized badges, unchanged-text reuse, mutation isolation, independent ownership and cleanup");
	return 0;
}
