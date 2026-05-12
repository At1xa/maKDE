#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "code-page.h"
#include "companion-code.h"

/* SkyLight 995bcbdd56563d16bfa10ab357c2a13e, null-output path of
 * reposition_one_menu_bar. The fifth instruction remains native. */
static const uintptr_t block = 0x185cf95bc;
static const uint32_t original[] = {
	0xb033c2c8, 0xf9453908, 0x6d403908, 0x6d412909, 0x14000151
};

int
mak4_companion_installed(intptr_t slide)
{
	return !memcmp((void *)(slide + block), mak4_code_jump,
	    sizeof(mak4_code_jump));
}

uint32_t *
mak4_companion_site(intptr_t slide)
{
	static const struct {
		uintptr_t address;
		size_t count;
		uint32_t words[10];
	} guards[] = {
		{0x185cf9510, 6, {0xb4000560, 0xaa0003f5, 0xf9403013,
		    0xb4000513, 0xaa0203f6, 0x1e60400b}},
		{0x185cf9b10, 4, {0xf85683a8, 0xb033c2c9, 0xf945a929,
		    0xf9400129}},
		{0x185cf9828, 7, {0xf90027f8, 0x6d0533e8, 0x6d062be9,
		    0xfd003beb, 0xf9003ff5, 0x9100a3e1, 0xaa1503e0}},
		{0x185cf95d4, 10, {0xf0309ca8, 0xf9419d08, 0xb4000148,
		    0xf9401108, 0xb4000108, 0xf9407108, 0xb40000c8,
		    0xf9414908, 0xb4000088, 0xf9400918}}
	};
	uint32_t *site = (uint32_t *)(slide + block);
	size_t i;

	for (i = 0; i < sizeof(guards) / sizeof(*guards); i++)
		if (memcmp((void *)(slide + guards[i].address),
		    guards[i].words, guards[i].count * sizeof(uint32_t)))
			return NULL;
	if (site[4] != original[4] ||
	    (!mak4_companion_installed(slide) &&
	    memcmp(site, original, sizeof(original))))
		return NULL;
	return site;
}

int
mak4_companion_patch(intptr_t slide, uintptr_t target,
    void (*patch)(uint32_t *, const uint32_t *, size_t))
{
	uint32_t *site, words[4];

	if (!(site = mak4_companion_site(slide)))
		return 0;
	if (target) {
		words[0] = mak4_code_jump[0];
		words[1] = mak4_code_jump[1];
		words[2] = target;
		words[3] = target >> 32;
		patch(site, words, 4);
	} else if (mak4_companion_installed(slide)) {
		patch(site, original, 4);
	}
	return 1;
}
