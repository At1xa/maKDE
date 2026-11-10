#include <stddef.h>
#include <stdint.h>

#include "companion-policy.h"

int
mak4_companion_policy(intptr_t slide, int retired,
    void (*patch)(uint32_t *, const uint32_t *, size_t))
{
	/* macOS 27.2.1 (26B131): appearance policy moved to
	 * PKGManagedMenuSpaceGetMenuBarAppearance (Space +0xc8 -> context +0x18).
	 * Retain native path until output-free appearance is verified. */
	(void)slide;
	(void)retired;
	(void)patch;
	return 0;
}
