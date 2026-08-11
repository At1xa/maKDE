#include <CoreGraphics/CoreGraphics.h>
#include <dlfcn.h>
#include <mach/mach.h>
#include <ptrauth.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#include "../src/menubar/image-uuid.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: failed %s\n", __FILE__, __LINE__, #x); \
    exit(1); \
} } while (0)

struct Contract {
	uintptr_t address;
	uint32_t words[4];
	size_t count;
};

static void *
code(intptr_t slide, uintptr_t address)
{
	return ptrauth_sign_unauthenticated((void *)(slide + address),
	    ptrauth_key_function_pointer, 0);
}

static void
flushnulls(void (*flush)(void *, void **, void **, uint32_t))
{
	const unsigned counts[] = {1, 8, 32};
	void *windows[34], *regions;
	unsigned i, j;

	regions = mmap(NULL, vm_page_size, PROT_NONE,
	    MAP_PRIVATE | MAP_ANON, -1, 0);
	CHECK(regions != MAP_FAILED);
	for (i = 0; i < sizeof(counts) / sizeof(*counts); i++) {
		memset(windows, 0, sizeof(windows));
		windows[0] = (void *)(uintptr_t)1;
		windows[counts[i] + 1] = (void *)(uintptr_t)2;
		flush(NULL, windows + 1, regions, counts[i]);
		CHECK(windows[0] == (void *)(uintptr_t)1);
		CHECK(windows[counts[i] + 1] == (void *)(uintptr_t)2);
		for (j = 1; j <= counts[i]; j++)
			CHECK(!windows[j]);
		printf("PASS: flush skips %u null outputs without reading "
		    "their inaccessible region array\n", counts[i]);
	}
	CHECK(!munmap(regions, vm_page_size));
}

int
main(void)
{
	const uint8_t uuid[] = {
		0x99, 0x5b, 0xcb, 0xdd, 0x56, 0x56, 0x3d, 0x16,
		0xbf, 0xa1, 0x0a, 0xb3, 0x57, 0xc2, 0xa1, 0x3e
	};
	const struct Contract contracts[] = {
		{0x185cf9518, {0xf9403013, 0xb4000513}, 2},
		{0x185cfa980, {0xf9403014, 0xb4000734}, 2},
		{0x185cf94cc, {0xd503237f, 0xd10603ff, 0x6d0e3bef,
		    0x6d0f33ed}, 4},
		{0x185cfa954, {0xd503237f, 0xd10183ff, 0xa9044ff4,
		    0xa9057bfd}, 4},
		{0x185cf6a30, {0xd503237f, 0x6db63bef, 0x6d0133ed,
		    0x6d022beb}, 4},
		{0x185cf6a80, {0x3942cc08, 0x3500f848}, 2},
		{0x185de7b14, {0xd503237f, 0xd10103ff, 0xa9024ff4,
		    0xa9037bfd}, 4},
		{0x185de7b38, {0xb4000100, 0xf940fc08}, 2},
		{0x185ddd6e0, {0xd503237f, 0xd10203ff, 0x6d0123e9,
		    0xa9026ffc}, 4},
		{0x185ddd724, {0xf9400396, 0xf900039f, 0xb4001456}, 3},
		{0x185ddd9b4, {0x91002294, 0x9100239c, 0xf100077b,
		    0x54ffeb21}, 4}
	};
	void *anchor = dlsym(RTLD_DEFAULT, "SLSGetDisplayMenubarHeight");
	unsigned char space[0x200] = {0};
	CGRect (*reposition)(void *, uint32_t, double, double *);
	/* Native boolean flags use the low byte of the argument register. */
	void (*alpha)(void *, unsigned char);
	void (*rebuild)(void *, void *, unsigned char, int);
	void (*flush)(void *, void **, void **, uint32_t);
	float (*resolution)(void *);
	intptr_t slide;
	uintptr_t marker = 0x1234, after;
	size_t i;

	CHECK(mak4_symbol_uuid(anchor, uuid));
	slide = (intptr_t)ptrauth_strip(anchor,
	    ptrauth_key_function_pointer) - 0x185eac5bc;
	for (i = 0; i < sizeof(contracts) / sizeof(*contracts); i++)
		CHECK(!memcmp((void *)(slide + contracts[i].address),
		    contracts[i].words,
		    contracts[i].count * sizeof(uint32_t)));
	reposition = code(slide, 0x185cf94cc);
	alpha = code(slide, 0x185cfa954);
	rebuild = code(slide, 0x185cf6a30);
	resolution = code(slide, 0x185de7b14);
	flush = code(slide, 0x185ddd6e0);
	reposition(space, 0, 0, NULL);
	alpha(space, 0);
	space[0xb3] = 1;
	memcpy(space + 0x60, &marker, sizeof(marker));
	rebuild(space, NULL, 0, 0);
	memcpy(&after, space + 0x60, sizeof(after));
	CHECK(after == marker && space[0xb3] == 1);
	CHECK(resolution(NULL) == 0);
	flushnulls(flush);
	puts("PASS: null-output reposition and alpha, guarded rebuild "
	    "and null resolution");
	return 0;
}
