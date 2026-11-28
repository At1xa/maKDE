#ifndef MAK4_SCRIPTS_PROBE_HELPERS_H
#define MAK4_SCRIPTS_PROBE_HELPERS_H

#include <CommonCrypto/CommonDigest.h>
#include <CoreGraphics/CoreGraphics.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static inline id msg_id(id o, const char *s) { return ((id (*)(id, SEL))objc_msgSend)(o, sel_registerName(s)); }
static inline id msg_id1(id o, const char *s, id a) { return ((id (*)(id, SEL, id))objc_msgSend)(o, sel_registerName(s), a); }
static inline id msg_id_long(id o, const char *s, long a) { return ((id (*)(id, SEL, long))objc_msgSend)(o, sel_registerName(s), a); }
static inline id msg_id_dbl(id o, const char *s, double a) { return ((id (*)(id, SEL, double))objc_msgSend)(o, sel_registerName(s), a); }
static inline id msg_id_rect(id o, const char *s, CGRect a) { return ((id (*)(id, SEL, CGRect))objc_msgSend)(o, sel_registerName(s), a); }
static inline void msg_void(id o, const char *s) { ((void (*)(id, SEL))objc_msgSend)(o, sel_registerName(s)); }
static inline void msg_void1(id o, const char *s, id a) { ((void (*)(id, SEL, id))objc_msgSend)(o, sel_registerName(s), a); }
static inline void msg_void2(id o, const char *s, id a, id b) { ((void (*)(id, SEL, id, id))objc_msgSend)(o, sel_registerName(s), a, b); }
static inline void msg_void_bool(id o, const char *s, signed char a) { ((void (*)(id, SEL, signed char))objc_msgSend)(o, sel_registerName(s), a); }
static inline void msg_void_long(id o, const char *s, long a) { ((void (*)(id, SEL, long))objc_msgSend)(o, sel_registerName(s), a); }
static inline void msg_void_dbl(id o, const char *s, double a) { ((void (*)(id, SEL, double))objc_msgSend)(o, sel_registerName(s), a); }
static inline void msg_void_rect(id o, const char *s, CGRect a) { ((void (*)(id, SEL, CGRect))objc_msgSend)(o, sel_registerName(s), a); }
static inline void msg_void_rect_bool(id o, const char *s, CGRect a, signed char b) { ((void (*)(id, SEL, CGRect, signed char))objc_msgSend)(o, sel_registerName(s), a, b); }
static inline signed char msg_bool(id o, const char *s) { return ((signed char (*)(id, SEL))objc_msgSend)(o, sel_registerName(s)); }
static inline double msg_dbl(id o, const char *s) { return ((double (*)(id, SEL))objc_msgSend)(o, sel_registerName(s)); }
static inline long msg_long(id o, const char *s) { return ((long (*)(id, SEL))objc_msgSend)(o, sel_registerName(s)); }
static inline unsigned long msg_ulong(id o, const char *s) { return ((unsigned long (*)(id, SEL))objc_msgSend)(o, sel_registerName(s)); }
static inline CGRect msg_rect(id o, const char *s) { return ((CGRect (*)(id, SEL))objc_msgSend)(o, sel_registerName(s)); }
static inline id msg_cls(const char *c, const char *s) { return msg_id((id)objc_getClass(c), s); }

static inline int probe_dyld_mapped(const char *path) {
	for (uint32_t i = 0; i < _dyld_image_count(); i++)
		if (!strcmp(_dyld_get_image_name(i), path)) return 1;
	return 0;
}

static inline int probe_image_uuid(const void *base, unsigned char out[16]) {
	const struct mach_header_64 *h = (const struct mach_header_64 *)base;
	const unsigned char *at, *end;
	if (!h || h->magic != MH_MAGIC_64) return 0;
	at = (const unsigned char *)(h + 1); end = at + h->sizeofcmds;
	for (uint32_t i = 0; i < h->ncmds; i++) {
		const struct load_command *lc = (const struct load_command *)at;
		if ((size_t)(end - at) < sizeof(*lc) || lc->cmdsize < sizeof(*lc) || lc->cmdsize > (size_t)(end - at)) return 0;
		if (lc->cmd == LC_UUID && lc->cmdsize >= sizeof(struct uuid_command)) {
			memcpy(out, ((const struct uuid_command *)lc)->uuid, 16);
			return 1;
		}
		at += lc->cmdsize;
	}
	return 0;
}

static inline int
probe_window_info(long num, CGRect *out_bounds)
{
	CFArrayRef windows = CGWindowListCopyWindowInfo(kCGWindowListOptionAll, kCGNullWindowID);
	CFIndex i;
	long cand;
	int found = 0;

	if (!windows)
		return -1;
	for (i = 0; i < CFArrayGetCount(windows); i++) {
		CFDictionaryRef w = CFArrayGetValueAtIndex(windows, i);
		if (CFNumberGetValue(CFDictionaryGetValue(w, kCGWindowNumber),
		    kCFNumberLongType, &cand) && cand == num) {
			found = 1;
			if (out_bounds)
				CGRectMakeWithDictionaryRepresentation(
				    CFDictionaryGetValue(w, kCGWindowBounds), out_bounds);
			break;
		}
	}
	CFRelease(windows);
	return found;
}

static inline int
probe_method_sha256(const char *cls, const char *name, const char *enc,
    size_t count, char out[CC_SHA256_DIGEST_LENGTH * 2 + 1])
{
	unsigned char digest[CC_SHA256_DIGEST_LENGTH];
	Method m = class_getInstanceMethod(objc_getClass(cls), sel_registerName(name));
	const void *code;
	size_t i;

	if (!m || strcmp(method_getTypeEncoding(m), enc) != 0)
		return 0;
	code = ptrauth_strip((void *)method_getImplementation(m),
	    ptrauth_key_function_pointer);
	CC_SHA256(code, (CC_LONG)count, digest);
	for (i = 0; i < sizeof(digest); i++)
		snprintf(out + 2 * i, 3, "%02x", digest[i]);
	return 1;
}

#endif
