#ifndef MAK4_BADGE_TEXT_H
#define MAK4_BADGE_TEXT_H

/* Requires CoreFoundation. Zero before use; each button owns its cache. */
struct mak4_badge_text {
	CFStringRef label, text;
	CFLocaleRef locale;
	CFNumberFormatterRef formatter;
};

#ifdef __cplusplus
extern "C" {
#endif
/* A NULL locale selects the current locale. Returns borrowed text. */
CFStringRef mak4_badge_text(struct mak4_badge_text *cache,
    CFStringRef label, CFLocaleRef locale);
void mak4_badge_text_clear(struct mak4_badge_text *cache);
#ifdef __cplusplus
}
#endif
#endif
