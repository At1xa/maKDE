#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <ptrauth.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../src/menubar/code-page.h"
#include "../src/menubar/skylight-build.h"

static intptr_t
skylight_slide(void)
{
	uint32_t i, n = _dyld_image_count();

	for (i = 0; i < n; i++) {
		const char *name = _dyld_get_image_name(i);
		if (name && strstr(name, "/SkyLight.framework/"))
			return _dyld_get_image_vmaddr_slide(i);
	}
	return 0;
}

int
main(void)
{
	intptr_t slide = skylight_slide();
	void *sym = dlsym(RTLD_DEFAULT, "SLSMainConnectionID");
	uint32_t *site, *target;
	typedef void (*decode_fn)(CFDictionaryRef, uint32_t *);
	decode_fn decode;
	CFMutableDictionaryRef dict;
	int32_t zero = 0, w1 = 101, w2 = 102, w3 = 103, w4 = 104, got_maxx;
	int64_t zero64 = 0;
	double maxx = 120.0;
	int8_t rev = 1;
	CFStringRef k1, k2, k3;
	CFNumberRef n0, n0_64, nw1, nw2, nw3, nw4, nmaxx, nrev;
	uint32_t out[28], branch = 0x1400001b, orig = 0x91001276;
	float reveal;
	int code = 0;
	const char *err;

	if (!slide || !sym || !mak4_skylight_build(sym)) {
		fprintf(stderr, "SkyLight build mismatch\n");
		return 2;
	}
	site = (uint32_t *)(0x185d5737cULL + slide);
	target = (uint32_t *)(0x185d573e8ULL + slide);
	printf("site=%08x %08x %08x target=%08x\n",
	    site[0], site[1], site[2], target[0]);
	if (site[0] != 0x91001276 || site[1] != 0x91002277 ||
	    site[2] != 0x91003278 || target[0] != 0xf9000bff) {
		fprintf(stderr, "instruction mismatch\n");
		return 3;
	}
	decode = (decode_fn)ptrauth_sign_unauthenticated(
	    (void *)(0x185d5727cULL + slide), ptrauth_key_function_pointer, 0);

	dict = CFDictionaryCreateMutable(NULL, 0,
	    &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	k1 = **(CFStringRef **)(0x1ed553128ULL + slide);
	k2 = **(CFStringRef **)(0x1ed553158ULL + slide);
	k3 = **(CFStringRef **)(0x1ed553118ULL + slide);
	n0 = CFNumberCreate(NULL, kCFNumberSInt32Type, &zero);
	n0_64 = CFNumberCreate(NULL, kCFNumberSInt64Type, &zero64);
	nw1 = CFNumberCreate(NULL, kCFNumberSInt32Type, &w1);
	nw2 = CFNumberCreate(NULL, kCFNumberSInt32Type, &w2);
	nw3 = CFNumberCreate(NULL, kCFNumberSInt32Type, &w3);
	nw4 = CFNumberCreate(NULL, kCFNumberSInt32Type, &w4);
	nmaxx = CFNumberCreate(NULL, kCFNumberFloat64Type, &maxx);
	nrev = CFNumberCreate(NULL, kCFNumberSInt8Type, &rev);

	CFDictionarySetValue(dict, k1, n0);
	CFDictionarySetValue(dict, k2, n0_64);
	CFDictionarySetValue(dict, k3, n0);
	CFDictionarySetValue(dict, CFSTR("kSLMenuBarImageWindowLight"), nw1);
	CFDictionarySetValue(dict, CFSTR("kSLMenuBarImageWindowDark"), nw2);
	CFDictionarySetValue(dict, CFSTR("kSLMenuBarInactiveImageWindowLight"), nw3);
	CFDictionarySetValue(dict, CFSTR("kSLMenuBarInactiveImageWindowDark"), nw4);
	CFDictionarySetValue(dict, CFSTR("kSLMenuBarFirstMenuMaxX"), nmaxx);
	CFDictionarySetValue(dict, CFSTR("kSLMenuBarIsRevealedKey"), nrev);

	decode(dict, out);
	memcpy(&reveal, (char *)out + 0x20, sizeof(reveal));
	memcpy(&got_maxx, (char *)out + 0x6c, sizeof(got_maxx));
	printf("before: ids=%u,%u,%u,%u maxx=%d reveal=%.1f\n",
	    out[0], out[1], out[2], out[3], got_maxx, reveal);
	if (out[0] != 101 || out[1] != 102 || out[2] != 103 || out[3] != 104 ||
	    got_maxx != 120 || reveal != 1.0f)
		return 4;

	err = mak4_code_page_patch(site, &branch, 1, &code);
	if (err) {
		fprintf(stderr, "patch failed: %s (%d)\n", err, code);
		return 5;
	}
	decode(dict, out);
	memcpy(&reveal, (char *)out + 0x20, sizeof(reveal));
	memcpy(&got_maxx, (char *)out + 0x6c, sizeof(got_maxx));
	printf("gated:  ids=%u,%u,%u,%u maxx=%d reveal=%.1f\n",
	    out[0], out[1], out[2], out[3], got_maxx, reveal);
	if (out[0] != 0 || out[1] != 0 || out[2] != 0 || out[3] != 0 ||
	    got_maxx != 120 || reveal != 1.0f)
		return 6;

	err = mak4_code_page_patch(site, &orig, 1, &code);
	if (err) {
		fprintf(stderr, "restore failed: %s (%d)\n", err, code);
		return 7;
	}
	decode(dict, out);
	printf("after:  ids=%u,%u,%u,%u\n", out[0], out[1], out[2], out[3]);
	if (out[0] != 101 || out[1] != 102 || out[2] != 103 || out[3] != 104)
		return 8;
	puts("PASS: _PKGGetPerMenuBarDataFromDictionary source-ID gate verified on macOS 14.5 (23F79)");
	return 0;
}
