#include <CommonCrypto/CommonDigest.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dlfcn.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/menubar/image-uuid.h"
#include "../src/objc.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: failed %s\n", __FILE__, __LINE__, #x); \
    exit(1); \
} } while (0)

static unsigned destroyed;
static Class fixture;

static void
deallocated(id self, SEL selector)
{
	struct objc_super parent = {self, class_getSuperclass(fixture)};

	++destroyed;
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&parent,
	    selector);
}

static void **
context(void)
{
	void **value = calloc(1, 0x78);
	unsigned i;

	CHECK(value);
	for (i = 0; i < 14; i++)
		value[i] = MSG(id, fixture, "new");
	return value;
}

static void *
routine(intptr_t slide, uintptr_t address, size_t length,
    const unsigned char expected[CC_SHA256_DIGEST_LENGTH])
{
	const uint32_t prefix[] = {
		0xd503237f, 0xa9be4ff4, 0xa9017bfd, 0x910043fd
	};
	const void *code = (const void *)(slide + address);
	unsigned char digest[CC_SHA256_DIGEST_LENGTH];

	CHECK(!memcmp(code, prefix, sizeof(prefix)));
	CC_SHA256(code, (CC_LONG)length, digest);
	CHECK(!memcmp(digest, expected, sizeof(digest)));
	return ptrauth_sign_unauthenticated((void *)code,
	    ptrauth_key_function_pointer, 0);
}

static void
clearcase(void (*clear)(void *), int output)
{
	unsigned char space[0x200] = {0}, window[0x900] = {0};
	void **model = context(), *pointer = output ? window : NULL;
	void *remaining_output, *remaining_context;
	CGColorSpaceRef color = CGColorSpaceCreateDeviceRGB();
	double reveal = .25;
	unsigned before = destroyed;

	CHECK(color);
	memcpy(space + 0x60, &pointer, sizeof(pointer));
	memcpy(space + 0xc8, &model, sizeof(model));
	memcpy(space + 0x80, &reveal, sizeof(reveal));
	memcpy(space + 0xc0, &color, sizeof(color));
	clear(space);
	memcpy(&remaining_output, space + 0x60, sizeof(remaining_output));
	memcpy(&remaining_context, space + 0xc8, sizeof(remaining_context));
	memcpy(&reveal, space + 0x80, sizeof(reveal));
	CHECK(destroyed == before + 14);
	CHECK(!remaining_output && !remaining_context && reveal == 1);
	printf("outputInitially=%d released=14 output=null context=null "
	    "reveal=%.2f\n", output, reveal);
	clear(space);
	CHECK(destroyed == before + 14);
}

static void
selective(void (*destroy)(void *))
{
	unsigned char space[0x200], expected[sizeof(space)];
	void **model, *saved;
	unsigned before = destroyed, i;
	double reveal = .25, target = .75, value;

	memset(space, 0x5a, sizeof(space));
	memset(space + 0x60, 0, sizeof(void *));
	memcpy(space + 0x80, &reveal, sizeof(reveal));
	memcpy(space + 0x88, &target, sizeof(target));
	memcpy(expected, space, sizeof(space));
	memset(expected + 0xc8, 0, sizeof(void *));
	for (i = 0; i < 3; i++) {
		model = context();
		memcpy(space + 0xc8, &model, sizeof(model));
		memcpy(&saved, space + 0xc8, sizeof(saved));
		destroy(saved);
		free(saved);
		memset(space + 0xc8, 0, sizeof(saved));
		CHECK(destroyed == before + (i + 1) * 14);
		CHECK(!memcmp(space, expected, sizeof(space)));
		memcpy(&value, space + 0x80, sizeof(value));
		CHECK(value == reveal);
		memcpy(&value, space + 0x88, sizeof(value));
		CHECK(value == target);
	}
	puts("PASS: isolated context release preserves every other Space byte "
	    "through three synthetic context replacements");
}

int
main(void)
{
	const uint8_t uuid[] = {
		0x99, 0x5b, 0xcb, 0xdd, 0x56, 0x56, 0x3d, 0x16,
		0xbf, 0xa1, 0x0a, 0xb3, 0x57, 0xc2, 0xa1, 0x3e
	};
	const unsigned char destructor_hash[] = {
		0x18, 0xb4, 0xcb, 0x66, 0x2d, 0x9a, 0xcb, 0x13,
		0x86, 0x75, 0x08, 0x89, 0x09, 0x48, 0x67, 0xa8,
		0x15, 0x6b, 0x0c, 0x0f, 0x7c, 0xca, 0xcc, 0xc3,
		0x8b, 0x37, 0xce, 0xef, 0x85, 0x01, 0x81, 0xff
	};
	const unsigned char clear_hash[] = {
		0xc6, 0x07, 0x39, 0x99, 0xec, 0xf1, 0x6e, 0xaa,
		0x64, 0xfb, 0x7b, 0x82, 0xf2, 0x61, 0x2b, 0xaa,
		0x7d, 0xe6, 0x10, 0x71, 0xad, 0x06, 0x8e, 0xae,
		0xf7, 0xf2, 0xec, 0x28, 0x62, 0x97, 0x48, 0x58
	};
	void *symbol = dlsym(RTLD_DEFAULT, "SLSGetDisplayMenubarHeight");
	void (*destroy)(void *), (*clear)(void *);
	void **model;
	intptr_t slide;
	id pool;

	CHECK(mak4_symbol_uuid(symbol, uuid));
	slide = (intptr_t)ptrauth_strip(symbol,
	    ptrauth_key_function_pointer) - 0x185eac5bc;
	destroy = routine(slide, 0x185cfdd70, 0x94, destructor_hash);
	clear = routine(slide, 0x185e03e80, 0x1a8, clear_hash);
	pool = MSG(id, CLS("NSAutoreleasePool"), "new");
	fixture = objc_allocateClassPair(objc_getClass("NSObject"),
	    "MAK4MenuContextProbe", 0);
	CHECK(fixture);
	CHECK(class_addMethod(fixture, sel_registerName("dealloc"),
	    (IMP)deallocated, "v16@0:8"));
	objc_registerClassPair(fixture);
	model = context();
	destroy(model);
	free(model);
	CHECK(destroyed == 14);
	clearcase(clear, 1);
	clearcase(clear, 0);
	CHECK(destroyed == 42);
	selective(destroy);
	CHECK(destroyed == 84);
	MSG(void, pool, "drain");
	objc_disposeClassPair(fixture);
	puts("PASS: admitted context teardown with and without an output; "
	    "repeated clear releases nothing twice");
	return 0;
}
