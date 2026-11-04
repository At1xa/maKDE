#include <CoreFoundation/CoreFoundation.h>
#include <stdlib.h>
#include <string.h>

#include "badge-text.h"

void
mak4_badge_text_clear(struct mak4_badge_text *cache)
{
	if (cache->label)
		CFRelease(cache->label);
	if (cache->text)
		CFRelease(cache->text);
	if (cache->locale)
		CFRelease(cache->locale);
	if (cache->formatter)
		CFRelease(cache->formatter);
	memset(cache, 0, sizeof(*cache));
}

static CFStringRef
format(struct mak4_badge_text *cache, CFStringRef label)
{
	char buffer[32];
	const char *digits;
	long long number;

	/* Badge.qml counts; preserve arbitrary macOS badge labels as text. */
	if (CFStringGetLength(label) < 20 &&
	    CFStringGetCString(label, buffer, sizeof(buffer),
	    kCFStringEncodingASCII)) {
		digits = buffer + (buffer[0] == '-');
		if (*digits &&
		    strspn(digits, "0123456789") == strlen(digits)) {
			number = strtoll(buffer, NULL, 10);
			if (number < 0)
				return CFRetain(CFSTR("—"));
			if (number > 9999)
				return CFRetain(CFSTR("9,999+"));
			if (!cache->formatter)
				cache->formatter = CFNumberFormatterCreate(
				    NULL, cache->locale,
				    kCFNumberFormatterDecimalStyle);
			return cache->formatter ?
			    CFNumberFormatterCreateStringWithValue(NULL,
			    cache->formatter, kCFNumberLongLongType,
			    &number) : NULL;
		}
	}
	return CFRetain(label);
}

CFStringRef
mak4_badge_text(struct mak4_badge_text *cache, CFStringRef label,
    CFLocaleRef locale)
{
	CFLocaleRef current;
	CFStringRef text, saved;

	if (!label || !CFStringGetLength(label)) {
		mak4_badge_text_clear(cache);
		return NULL;
	}
	current = locale ? CFRetain(locale) : CFLocaleCopyCurrent();
	if (!current)
		return NULL;
	if (!cache->locale || !CFEqual(current, cache->locale)) {
		mak4_badge_text_clear(cache);
		cache->locale = current;
	} else {
		CFRelease(current);
	}
	if (cache->text && cache->label && CFEqual(cache->label, label))
		return cache->text;
	text = format(cache, label);
	if (!text)
		return NULL;
	saved = CFStringCreateCopy(NULL, label);
	if (!saved) {
		CFRelease(text);
		return NULL;
	}
	if (cache->label)
		CFRelease(cache->label);
	if (cache->text)
		CFRelease(cache->text);
	cache->label = saved;
	cache->text = text;
	return text;
}
