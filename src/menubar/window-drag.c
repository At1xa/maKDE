/*
 * SkyLight window drag's menu exclusion region (macOS 27.2.1 26B131+).
 * Its block calls menu_bar_bounds_for_space, then copies v0..v2 into
 * v10,v9,v8 and loads the menu bar state before adding 1.0 to height (d3).
 * Enlarge only this rectangle. Display+0xd8 and the published menu height
 * remain Apple's; native Space eligibility and cross-display clipping remain
 * in windowDragCreateAllowedAndMenuBarRegions and its caller.
 */
#include <math.h>
#include <ptrauth.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "arm64-match.h"
#include "code-page.h"
#include "server-skylight.h"
#include "window-drag.h"

/*
 * Patch site (4 instructions right after `bl menu_bar_bounds_for_space`):
 *   mov.16b v10, v0
 *   mov.16b v9, v1
 *   mov.16b v8, v2
 *   ldr     x8, [x21, #0x458]
 */
static const uint32_t original[] = {
	0x4ea01c0a, 0x4ea11c29, 0x4ea21c48, 0xf9422ea8
};
/*
 * Unique post-site sequence (never overwritten by the patch, so re-install
 * and dylib reload still locate the site):
 *   cbz  x8, +0x10
 *   ldr  x8, [x8, #0x20]
 *   cbz  x8, +0x8
 *   ldr  x8, [x8, #0xd8]
 *   ldrb w9, [x8, #0x17c]
 *   cmp  w9, #0x1
 *   b.ne +0x10
 *   fmov d0, #1.0
 *   fadd d11, d3, d0
 */
static const uint32_t post_site[] = {
	0xb4000088, 0xf9401108, 0xb4000048, 0xf9406d08,
	0x3945f109, 0x7100053f, 0x54000081, 0x1e6e1000,
	0x1e60286b
};
static uint32_t *site;
__attribute__((visibility("hidden"))) double mak4_drag_height;
__attribute__((visibility("hidden"))) uintptr_t mak4_drag_resume;
__attribute__((visibility("hidden"))) unsigned long mak4_drag_calls;

void mak4_drag_entry(void);

__asm__(
    ".text\n"
    ".p2align 2\n"
    ".private_extern _mak4_drag_entry\n"
    "_mak4_drag_entry:\n"
    " adrp x16,_mak4_drag_calls@PAGE\n"
    " ldr x17,[x16,_mak4_drag_calls@PAGEOFF]\n"
    " add x17,x17,#1\n"
    " str x17,[x16,_mak4_drag_calls@PAGEOFF]\n"
    " stp d4,d5,[sp,#-16]!\n"
    " adrp x16,_mak4_drag_height@PAGE\n"
    " ldr d4,[x16,_mak4_drag_height@PAGEOFF]\n"
    " fmax d3,d3,d4\n"
    " ldp d4,d5,[sp],#16\n"
    " mov.16b v10,v0\n"
    " mov.16b v9,v1\n"
    " mov.16b v8,v2\n"
    " ldr x8,[x21,#0x458]\n"
    " adrp x16,_mak4_drag_resume@PAGE\n"
    " ldr x16,[x16,_mak4_drag_resume@PAGEOFF]\n"
    " br x16\n");

static void
jump(uint32_t words[4])
{
	uintptr_t entry;

	entry = (uintptr_t)ptrauth_strip((void *)mak4_drag_entry,
	    ptrauth_key_function_pointer);
	memcpy(words, mak4_code_jump, sizeof(mak4_code_jump));
	memcpy(words + 2, &entry, sizeof(entry));
}

unsigned long
mak4_window_drag_calls(void)
{
	return mak4_drag_calls;
}

int
mak4_window_drag_installed(void)
{
	uint32_t words[4];

	jump(words);
	return site && !memcmp(site, words, sizeof(words));
}

const char *
mak4_window_drag_install(intptr_t slide, double height,
    void (*patch)(uint32_t *, const uint32_t *, size_t))
{
	const uint32_t *text, *after;
	size_t count;
	uint32_t words[4];
	uint32_t *target;

	(void)slide;
	if (!isfinite(height) || height < 0 || height > 256)
		return "Invalid WindowServer drag reservation";
	if (!mak4_skylight_text(&text, &count))
		return "SkyLight __TEXT,__text unavailable";
	after = mak4_arm64_find_unique(text, count, post_site, NULL,
	    sizeof(post_site) / sizeof(post_site[0]));
	if (!after || (size_t)(after - text) < 6)
		return "SkyLight drag rectangle site not found";
	target = (uint32_t *)(uintptr_t)(after - 4);
	jump(words);
	if (memcmp(target, original, sizeof(original)) &&
	    !(target[0] == words[0] && target[1] == words[1]))
		return "SkyLight drag rectangle differs from the recovered build";
	/* Preceded by `mov x0, x20; bl menu_bar_bounds_for_space`. */
	if (target[-2] != 0xaa1403e0u || (target[-1] & 0xfc000000u) != 0x94000000u)
		return "SkyLight drag rectangle call site differs";
	site = target;
	mak4_drag_height = height;
	mak4_drag_resume = (uintptr_t)(target + 4);
	patch(target, words, 4);
	return NULL;
}

void
mak4_window_drag_remove(void (*patch)(uint32_t *, const uint32_t *, size_t))
{
	if (mak4_window_drag_installed())
		patch(site, original, 4);
	mak4_drag_height = 0;
}
