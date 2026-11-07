#include <CommonCrypto/CommonDigest.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dlfcn.h>
#include <mach/mach.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#include "../src/menubar/image-uuid.h"
#include "../src/menubar/menu-context.h"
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
    const uint32_t prefix[4],
    const unsigned char expected[CC_SHA256_DIGEST_LENGTH])
{
	const void *code = (const void *)(slide + address);
	unsigned char digest[CC_SHA256_DIGEST_LENGTH];

	CHECK(!memcmp(code, prefix, 4 * sizeof(*prefix)));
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
selective(void (*destroy)(void *), void *(*region)(void *))
{
	unsigned char space[0x200], expected[sizeof(space)];
	void **model;
	unsigned before = destroyed, i;
	double reveal = .25, target = .75, value;

	memset(space, 0x5a, sizeof(space));
	space[0xb3] = 0;
	memset(space + 0x60, 0, sizeof(void *));
	memcpy(space + 0x80, &reveal, sizeof(reveal));
	memcpy(space + 0x88, &target, sizeof(target));
	memcpy(expected, space, sizeof(space));
	memset(expected + 0xc8, 0, sizeof(void *));
	for (i = 0; i < 3; i++) {
		model = context();
		memcpy(space + 0xc8, &model, sizeof(model));
		CHECK(mak4_menu_context_clear(space, destroy));
		CHECK(!mak4_menu_context_clear(space, destroy));
		CHECK(destroyed == before + (i + 1) * 14);
		CHECK(!memcmp(space, expected, sizeof(space)));
		memcpy(&value, space + 0x80, sizeof(value));
		CHECK(value == reveal);
		memcpy(&value, space + 0x88, sizeof(value));
		CHECK(value == target);
		CHECK(!region(space));
		CHECK(!memcmp(space, expected, sizeof(space)));
	}
	puts("PASS: isolated context release preserves every other Space byte "
	    "through three synthetic context replacements");
}

static void
nullregion(void *(*region)(void *))
{
	unsigned char space[0x200] = {0}, saved[sizeof(space)];
	void *output;

	output = mmap(NULL, vm_page_size, PROT_NONE,
	    MAP_PRIVATE | MAP_ANON, -1, 0);
	CHECK(output != MAP_FAILED);
	memcpy(space + 0x60, &output, sizeof(output));
	memcpy(saved, space, sizeof(space));
	CHECK(!region(NULL));
	CHECK(!region(space));
	CHECK(!memcmp(space, saved, sizeof(space)));
	CHECK(!munmap(output, vm_page_size));
	puts("PASS: null-context flush region skips an inaccessible output "
	    "and preserves every Space byte");
}

int
main(void)
{
	const uint32_t allocation[] = {
		0xb4003b3c, 0x52800f00, 0x940c066b, 0xaa0003f3
	};
	const uint32_t replacement[] = {
		0xf9406680, 0xeb13001f, 0x540000a0, 0xb4000060,
		0x94001ae8, 0x940c04dd, 0xf9006693
	};
	const uint32_t consumer[] = {0xf9406697, 0xb4001957};
	const uint32_t prefix[] = {
		0xd503237f, 0xa9be4ff4, 0xa9017bfd, 0x910043fd
	};
	const uint32_t region_prefix[] = {
		0xd503237f, 0xd10103ff, 0x6d0123e9, 0xa9024ff4
	};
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
	const unsigned char region_hash[] = {
		0x9b, 0x4f, 0xe2, 0x2b, 0x01, 0xe7, 0xcb, 0x2d,
		0xa3, 0x7a, 0xd2, 0x1e, 0xb9, 0x48, 0x8d, 0x00,
		0xec, 0x25, 0x0d, 0xa9, 0xeb, 0xc7, 0x2a, 0xc5,
		0x86, 0xcb, 0xa7, 0xa7, 0x61, 0x83, 0xe0, 0xd7
	};
	void *symbol = dlsym(RTLD_DEFAULT, "SLSGetDisplayMenubarHeight");
	void (*destroy)(void *), (*clear)(void *);
	void *(*region)(void *);
	void **model;
	intptr_t slide;
	id pool;

	CHECK(mak4_symbol_uuid(symbol, uuid));
	slide = (intptr_t)ptrauth_strip(symbol,
	    ptrauth_key_function_pointer) - 0x185eac5bc;
	CHECK(!memcmp((void *)(slide + 0x185cf6bb4), allocation,
	    sizeof(allocation)));
	CHECK(!memcmp((void *)(slide + 0x185cf71c0), replacement,
	    sizeof(replacement)));
	CHECK(!memcmp((void *)(slide + 0x185cf737c), consumer,
	    sizeof(consumer)));
	destroy = routine(slide, 0x185cfdd70, 0x94, prefix, destructor_hash);
	clear = routine(slide, 0x185e03e80, 0x1a8, prefix, clear_hash);
	region = routine(slide, 0x185cf921c, 0x114, region_prefix,
	    region_hash);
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
	selective(destroy, region);
	CHECK(destroyed == 84);
	nullregion(region);
	MSG(void, pool, "drain");
	objc_disposeClassPair(fixture);
	puts("PASS: admitted context teardown with and without an output; "
	    "repeated clear releases nothing twice");
	return 0;
}
