#include <CoreFoundation/CoreFoundation.h>
#include <stdlib.h>
#include <string.h>
#include "badge-text.h"

void mak4_badge_text_clear(struct mak4_badge_text *c) {
	if (c->label) CFRelease(c->label);
	if (c->text) CFRelease(c->text);
	if (c->locale) CFRelease(c->locale);
	if (c->formatter) CFRelease(c->formatter);
	memset(c, 0, sizeof(*c));
}

static CFStringRef format(struct mak4_badge_text *c, CFStringRef label) {
	char buf[32];
	if (CFStringGetLength(label) < 20 && CFStringGetCString(label, buf, sizeof(buf), kCFStringEncodingASCII)) {
		const char *d = buf + (buf[0] == '-');
		if (*d && strspn(d, "0123456789") == strlen(d)) {
			long long n = strtoll(buf, NULL, 10);
			if (n < 0) return CFRetain(CFSTR("—"));
			if (n > 9999) return CFRetain(CFSTR("9,999+"));
			if (!c->formatter) c->formatter = CFNumberFormatterCreate(NULL, c->locale, kCFNumberFormatterDecimalStyle);
			return c->formatter ? CFNumberFormatterCreateStringWithValue(NULL, c->formatter, kCFNumberLongLongType, &n) : NULL;
		}
	}
	return CFRetain(label);
}

CFStringRef mak4_badge_text(struct mak4_badge_text *c, CFStringRef label, CFLocaleRef locale) {
	CFLocaleRef cur;
	CFStringRef text, saved;
	if (!label || !CFStringGetLength(label)) { mak4_badge_text_clear(c); return NULL; }
	if (!(cur = locale ? CFRetain(locale) : CFLocaleCopyCurrent())) return NULL;
	if (!c->locale || !CFEqual(cur, c->locale)) { mak4_badge_text_clear(c); c->locale = cur; }
	else CFRelease(cur);
	if (c->text && c->label && CFEqual(c->label, label)) return c->text;
	if (!(text = format(c, label))) return NULL;
	if (!(saved = CFStringCreateCopy(NULL, label))) { CFRelease(text); return NULL; }
	if (c->label) CFRelease(c->label);
	if (c->text) CFRelease(c->text);
	c->label = saved;
	return (c->text = text);
}
