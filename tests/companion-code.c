#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/menubar/companion-code.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: failed %s\n", __FILE__, __LINE__, #x); \
    exit(1); \
} } while (0)

static uint32_t image[0x620 / 4];
static unsigned writes;

static void
patch(uint32_t *site, const uint32_t *words, size_t count)
{
	CHECK(site == image + 0xbc / 4 && count == 4);
	CHECK(site[4] == 0x14000151);
	memcpy(site, words, count * sizeof(*words));
	writes++;
}

int
main(void)
{
	static const struct {
		size_t offset, count;
		uint32_t words[10];
	} native[] = {
		{0x10, 6, {0xb4000560, 0xaa0003f5, 0xf9403013,
		    0xb4000513, 0xaa0203f6, 0x1e60400b}},
		{0xbc, 5, {0xb033c2c8, 0xf9453908, 0x6d403908,
		    0x6d412909, 0x14000151}},
		{0xd4, 10, {0xf0309ca8, 0xf9419d08, 0xb4000148,
		    0xf9401108, 0xb4000108, 0xf9407108, 0xb40000c8,
		    0xf9414908, 0xb4000088, 0xf9400918}},
		{0x328, 7, {0xf90027f8, 0x6d0533e8, 0x6d062be9,
		    0xfd003beb, 0xf9003ff5, 0x9100a3e1, 0xaa1503e0}},
		{0x610, 4, {0xf85683a8, 0xb033c2c9, 0xf945a929,
		    0xf9400129}}
	};
	const uintptr_t target = UINT64_C(0x123456789abcdef0);
	intptr_t slide = (intptr_t)image - 0x185cf9500;
	uint32_t *site = image + 0xbc / 4, *word;
	size_t i, j;

	for (i = 0; i < sizeof(native) / sizeof(*native); i++)
		memcpy((unsigned char *)image + native[i].offset,
		    native[i].words, native[i].count * sizeof(uint32_t));
	CHECK(mak4_companion_site(slide) == site);
	CHECK(!mak4_companion_installed(slide));
	CHECK(mak4_companion_patch(slide, 0, patch) && !writes);
	for (i = 0; i < sizeof(native) / sizeof(*native); i++) {
		for (j = 0; j < native[i].count; j++) {
			word = image + native[i].offset / 4 + j;
			*word ^= 1;
			CHECK(!mak4_companion_site(slide));
			CHECK(!mak4_companion_patch(slide, target, patch));
			CHECK(!writes);
			*word ^= 1;
		}
	}
	CHECK(mak4_companion_patch(slide, target, patch) && writes == 1);
	CHECK(mak4_companion_installed(slide));
	CHECK(site[0] == 0x58000050 && site[1] == 0xd61f0200);
	CHECK(site[2] == 0x9abcdef0 && site[3] == 0x12345678);
	CHECK(mak4_companion_site(slide) == site);
	site[4] ^= 1;
	CHECK(!mak4_companion_patch(slide, 0, patch) && writes == 1);
	site[4] ^= 1;
	CHECK(mak4_companion_patch(slide, target + 4, patch));
	CHECK(site[2] == 0x9abcdef4 && writes == 2);
	CHECK(mak4_companion_patch(slide, 0, patch) && writes == 3);
	CHECK(!memcmp(site, native[1].words, 5 * sizeof(*site)));
	CHECK(!mak4_companion_installed(slide));
	puts("PASS: companion admission rejects each changed instruction; "
	    "patch replacement and restoration preserve "
	    "the native continuation");
	return 0;
}
