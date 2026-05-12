/*
 * SkyLight 995bcbdd-5656-3d16-bfa1-0ab357c2a13e, window drag's menu
 * exclusion region. Its block at 0x185dca2e0 calls menu_bar_bounds_for_space
 * at +0xa4, then copies d0..d3 into d10,d9,d8,d11, adding one to height.
 * Enlarge only this rectangle. Display+0xd8 and the published menu height
 * remain Apple's; native Space eligibility and cross-display clipping remain
 * in windowDragCreateAllowedAndMenuBarRegions and its caller.
 */
#include <math.h>
#include <ptrauth.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "code-page.h"
#include "window-drag.h"

static const uintptr_t address = 0x185dca388;
static const uint32_t original[] = {
	0x1e60400a, 0x1e604029, 0x1e604048, 0x1e6e1000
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
    " fmov d10,d0\n"
    " fmov d9,d1\n"
    " fmov d8,d2\n"
    " fmov d0,#1.0\n"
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
	uint32_t words[4];
	uint32_t *target;

	if (!slide || !isfinite(height) || height < 0 || height > 256)
		return "Invalid WindowServer drag reservation";
	target = (uint32_t *)(address + slide);
	jump(words);
	if (memcmp(target, original, sizeof(original)) &&
	    !(target[0] == words[0] && target[1] == words[1]))
		return "SkyLight drag rectangle differs from the recovered build";
	/* The following instruction adds one to the exclusion height. */
	if (target[4] != 0x1e60286b || target[-1] != 0x97fcbac4)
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
