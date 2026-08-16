#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "companion-policy.h"

int
mak4_companion_policy(intptr_t slide, int retired,
    void (*patch)(uint32_t *, const uint32_t *, size_t))
{
	/* SkyLight 995bcbdd-5656-3d16-bfa1-0ab357c2a13e:
	 * rebuild_one_menu_bar forces zero reveal at 185cf8960 without an output.
	 * Retired outputs still use the native AppMenuBarInfo visibility checks.
	 */
	static const uint32_t before[] = {0xf9403288};
	static const uint32_t after[] = {
		0xf9406688, 0xb40000c8, 0x3941c508, 0x34000088
	};
	const uint32_t original = 0xb40001c8, replacement = 0xd503201f;
	uint32_t word, *site;

	site = (uint32_t *)(slide + 0x185cf8914);
	if (memcmp(site - 1, before, sizeof(before)) ||
	    memcmp(site + 1, after, sizeof(after)) ||
	    (*site != original && *site != replacement))
		return 0;
	word = retired ? replacement : original;
	if (*site != word)
		patch(site, &word, 1);
	return 1;
}
