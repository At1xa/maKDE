#include <libkern/OSCacheControl.h>
#include <mach/mach.h>
#include <ptrauth.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <sys/mman.h>

#include "menu-status.h"
#include "code-page.h"
#include "menu-status-code.h"

static struct mak4_menu_status *status;

__attribute__((visibility("hidden"))) uintptr_t mak4_menu_status_resume;

__attribute__((used, visibility("hidden"))) void
mak4_menu_status_rebuilt(void *space)
{
	mak4_menu_status_rebuild(status, space);
}

/* The native prologue signs this stub's return. Keep the Space in x19
 * across the original call, then apply the C status policy. */
__asm__(".text\n.p2align 2\n"
        ".private_extern _mak4_menu_status_entry\n"
        "_mak4_menu_status_entry:\n"
        "stp x29,x30,[sp,#-32]!\nmov x29,sp\nstr x19,[sp,#16]\n"
        "mov x19,x0\nadrp x16,_mak4_menu_status_resume@PAGE\n"
        "ldr x16,[x16,_mak4_menu_status_resume@PAGEOFF]\nblr x16\n"
        "mov x0,x19\nbl _mak4_menu_status_rebuilt\n"
        "ldr x19,[sp,#16]\nldp x29,x30,[sp],#32\nret\n");
extern void mak4_menu_status_entry(void);

static uintptr_t
entry(void)
{
	return (uintptr_t)ptrauth_strip((void *)mak4_menu_status_entry,
	                                ptrauth_key_function_pointer);
}

int
mak4_menu_status_hooked(const uint32_t *site)
{
	return !memcmp(site, mak4_code_jump, sizeof(mak4_code_jump));
}

int
mak4_menu_status_hook_owns(const uint32_t *site)
{
	uintptr_t target = entry();

	return mak4_menu_status_hooked(site) &&
	       !memcmp(site + 2, &target, sizeof(target));
}

const char *
mak4_menu_status_hook(uint32_t *site, const uint32_t original[4],
                      struct mak4_menu_status *state,
                      void (*patch)(uint32_t *, const uint32_t *, size_t))
{
	uint32_t replacement[4];
	uintptr_t target = entry(), next = (uintptr_t)(site + 4);
	void *page;

	if (!mak4_menu_status_resume) {
		switch (mak4_code_page_continuation(original, next, &page)) {
		case MAK4_CONTINUATION_ALLOC:
			return "Cannot allocate a SkyLight continuation";
		case MAK4_CONTINUATION_EXEC:
			return "SkyLight continuation cannot be executable";
		}
		/* An original rebuild may return here after hook removal.
		 * Retain the continuation until image unload. */
		mak4_menu_status_resume = (uintptr_t)page;
	}
	status = state;
	memcpy(replacement, mak4_code_jump, sizeof(mak4_code_jump));
	memcpy(replacement + 2, &target, sizeof(target));
	patch(site, replacement, 4);
	return NULL;
}
