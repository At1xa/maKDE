#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "companion-policy.h"

int
mak4_companion_policy(intptr_t slide, int retired,
    void (*patch)(uint32_t *, const uint32_t *, size_t))
{
	/* SkyLight 995bcbdd-5656-3d16-bfa1-0ab357c2a13e:
	 * Without an output, rebuild_one_menu_bar forces zero reveal at
	 * 185cf8960. Retired outputs keep AppMenuBarInfo visibility checks.
	 */
	static const uint32_t before[] = {0xf9403288};
	static const uint32_t after[] = {
		0xf9406688, 0xb40000c8, 0x3941c508, 0x34000088
	};
	static const uint32_t independent[] = {
		0xb940a688, 0xd503201f, 0xd503201f, 0x34000088
	};
	const uint32_t original = 0xb40001c8, replacement = 0xd503201f;
	const uint32_t *appearance = retired ? independent : after;
	uint32_t word, *site;

	site = (uint32_t *)(slide + 0x185cf8914);
	if (memcmp(site - 1, before, sizeof(before)) ||
	    (memcmp(site + 1, after, sizeof(after)) &&
	    memcmp(site + 1, independent, sizeof(independent))) ||
	    (*site != original && *site != replacement))
		return 0;
	word = retired ? replacement : original;
	if (*site != word)
		patch(site, &word, 1);
	/* Space+0xa4 carries the replacement bar's appearance. Preserve the
	 * app's native light/dark policy without a drawing context. */
	if (memcmp(site + 1, appearance, 3 * sizeof(*appearance)))
		patch(site + 1, appearance, 3);
	return 1;
}
