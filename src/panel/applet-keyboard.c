/* Keyboard input source state monitor for the System Tray. */
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "tray-applets.h"

extern CFTypeRef TISCopyCurrentKeyboardInputSource(void);
extern CFArrayRef TISCreateInputSourceList(CFDictionaryRef, Boolean);
extern void *TISGetInputSourceProperty(CFTypeRef, CFStringRef);
extern const CFStringRef kTISPropertyInputSourceCategory,
	kTISPropertyInputSourceIsSelectCapable,
	kTISCategoryKeyboardInputSource, kTISPropertyInputSourceLanguages,
	kTISNotifySelectedKeyboardInputSourceChanged,
	kTISNotifyEnabledKeyboardInputSourcesChanged;

static int kb_on, kb_sel_observed;
static TrayStateChanged kb_cb;
static void *kb_ctx;
static CFArrayRef kb_sources_cache;
static int kb_sources_observed;

void
tray_keyboard_trim_cache(void)
{
	if (kb_sources_cache) {
		CFRelease(kb_sources_cache);
		kb_sources_cache = NULL;
	}
}

static void kb_note(CFNotificationCenterRef, void *, CFNotificationName,
                    const void *, CFDictionaryRef);

static void
kb_sources_ensure_observer(void)
{
	if (!kb_sources_observed) {
		kb_sources_observed = 1;
		CFNotificationCenterAddObserver(
			CFNotificationCenterGetDistributedCenter(),
			&kb_sources_observed, kb_note,
			kTISNotifyEnabledKeyboardInputSourcesChanged, NULL,
			CFNotificationSuspensionBehaviorDeliverImmediately);
	}
}

CFArrayRef
tray_keyboard_sources(void)
{
	const void *k[2] = { kTISPropertyInputSourceCategory,
	                     kTISPropertyInputSourceIsSelectCapable };
	const void *v[2] = { kTISCategoryKeyboardInputSource, kCFBooleanTrue };
	CFDictionaryRef f;

	kb_sources_ensure_observer();
	if (kb_sources_cache)
		return kb_sources_cache;
	f = CFDictionaryCreate(0, k, v, 2, &kCFTypeDictionaryKeyCallBacks,
	                       &kCFTypeDictionaryValueCallBacks);
	if (f) {
		kb_sources_cache = TISCreateInputSourceList(f, 0);
		CFRelease(f);
	}
	return kb_sources_cache;
}

size_t
tray_keyboard_count(void)
{
	CFArrayRef s = tray_keyboard_sources();

	return s ? (size_t)CFArrayGetCount(s) : 0;
}

static void
format_lang(const char *lang, char *ic, size_t isz, char *lb, size_t lsz)
{
	char *d;
	int has = 0;

	if (ic && isz)
		ic[0] = '\0';
	if (lb && lsz)
		lb[0] = '\0';
	if (lang && *lang) {
		if (lb && lsz) {
			snprintf(lb, lsz, "%s", lang);
			if ((d = strchr(lb, '-')))
				*d = '\0';
			has = lb[0] != '\0';
		} else {
			has = lang[0] != '-';
		}
	}
	if (ic && isz)
		snprintf(ic, isz, "%s", has ? "" : "input-keyboard");
}

void
tray_keyboard_format(size_t src, const char *lang, char *ic, size_t isz,
                     char *lb, size_t lsz)
{
	if (ic && isz)
		ic[0] = '\0';
	if (lb && lsz)
		lb[0] = '\0';
	if (src <= 1)
		return;
	format_lang(lang, ic, isz, lb, lsz);
}

static void
read_current_lang(char *raw, size_t cap)
{
	CFTypeRef src;

	raw[0] = '\0';
	if ((src = TISCopyCurrentKeyboardInputSource())) {
		CFArrayRef l = TISGetInputSourceProperty(
			src, kTISPropertyInputSourceLanguages);
		if (l && CFArrayGetCount(l) &&
		    !CFStringGetCString(CFArrayGetValueAtIndex(l, 0), raw,
		                        (CFIndex)cap, kCFStringEncodingUTF8))
			raw[0] = '\0';
		CFRelease(src);
	}
}

void
tray_keyboard_read(char *ic, size_t isz, char *lb, size_t lsz)
{
	char raw[64] = "";
	size_t n = tray_keyboard_count();

	if (n > 1)
		read_current_lang(raw, sizeof(raw));
	tray_keyboard_format(n, raw, ic, isz, lb, lsz);
}

void
tray_keyboard_display(char *ic, size_t isz, char *lb, size_t lsz)
{
	char raw[64] = "";

	read_current_lang(raw, sizeof(raw));
	format_lang(raw, ic, isz, lb, lsz);
}

static void
kb_sync_sel_observer(int want)
{
	CFNotificationCenterRef c = CFNotificationCenterGetDistributedCenter();

	if (want && !kb_sel_observed) {
		kb_sel_observed = 1;
		CFNotificationCenterAddObserver(
			c, &kb_on, kb_note,
			kTISNotifySelectedKeyboardInputSourceChanged, NULL,
			CFNotificationSuspensionBehaviorDeliverImmediately);
	} else if (!want && kb_sel_observed) {
		kb_sel_observed = 0;
		CFNotificationCenterRemoveObserver(
			c, &kb_on,
			kTISNotifySelectedKeyboardInputSourceChanged, NULL);
	}
}

static void
kb_note(CFNotificationCenterRef c, void *o, CFNotificationName n,
        const void *obj, CFDictionaryRef info)
{
	char ic[32], lb[16];

	(void)c;
	(void)o;
	(void)n;
	(void)obj;
	(void)info;
	if (n && CFEqual(n, kTISNotifyEnabledKeyboardInputSourcesChanged))
		tray_keyboard_trim_cache();
	if (kb_on) {
		kb_sync_sel_observer(tray_keyboard_count() > 1);
		if (kb_cb) {
			tray_keyboard_read(ic, sizeof(ic), lb, sizeof(lb));
			kb_cb(ic, lb, kb_ctx);
		}
	}
}

void
tray_keyboard_start(TrayStateChanged cb, void *ctx)
{
	tray_keyboard_stop();
	kb_cb = cb;
	kb_ctx = ctx;
	kb_on = 1;
	kb_sources_ensure_observer();
	kb_note(NULL, NULL, NULL, NULL, NULL);
}

void
tray_keyboard_stop(void)
{
	CFNotificationCenterRef c = CFNotificationCenterGetDistributedCenter();

	if (kb_sources_observed) {
		kb_sources_observed = 0;
		CFNotificationCenterRemoveObserver(
			c, &kb_sources_observed,
			kTISNotifyEnabledKeyboardInputSourcesChanged, NULL);
		tray_keyboard_trim_cache();
	}
	kb_sync_sel_observer(0);
	if (!kb_on)
		return;
	kb_on = 0;
	kb_cb = NULL;
	kb_ctx = NULL;
}
