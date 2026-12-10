#include "helpers.h"
#include <CoreGraphics/CGGeometry.h>
#include <mach/mach.h>
#include <ptrauth.h>
#include <stdint.h>
#include <sys/mman.h>

#include "../src/menubar/code-page.h"
#include "../src/menubar/server-sky.h"

static uint32_t space[0x140 / sizeof(uint32_t)];
static int fake_queue;
static unsigned calls;
static void *vtable[2];

static void
patch(uint32_t *site, const uint32_t *words, size_t count)
{
	CHECK(!mak4_code_page_patch(site, words, count, NULL));
}

static void
fake_debounce(void *s, double delay)
{
	(void)s;
	(void)delay;
}

static void
fake_deschedule(void *q, void (*d)(void *, double), void *s)
{
	(void)q;
	(void)d;
	(void)s;
}

static void
fake_dtor(void *ctx)
{
	CHECK(space[0] == ++calls);
	free(ctx);
}

static void
install_ctx(void)
{
	void **ctx = calloc(2, sizeof(void *));
	void *fn =
		ptrauth_strip((void *)fake_dtor, ptrauth_key_function_pointer);

	CHECK(ctx);
	vtable[0] = NULL;
	vtable[1] = ptrauth_sign_unauthenticated(
		fn, ptrauth_key_function_pointer,
		ptrauth_blend_discriminator(&vtable[1], 0xab42));
	ctx[0] = ptrauth_sign_unauthenticated(
		(void *)vtable, ptrauth_key_process_independent_data,
		ptrauth_blend_discriminator(ctx, 0x540a));
	memcpy((unsigned char *)space + 0xc8, &ctx, sizeof(ctx));
}

int
main(void)
{
	/* pacibsp; ldr w8,[x0]; add w8,w8,#1; str w8,[x0]; retab. */
	const uint32_t original[] = { 0xd503237f, 0xb9400008, 0x11000508,
	                              0xb9000008, 0xd65f0fff };
	struct mak4_menu_context_ops ops = {
		&fake_queue,
		fake_debounce,
		fake_deschedule,
	};
	struct mak4_menu_status state = { 1, 0, 0, &ops };
	uint32_t *site = mmap(NULL, vm_page_size, PROT_READ | PROT_WRITE,
	                      MAP_PRIVATE | MAP_ANON, -1, 0);
	void (*call)(void *);

	CHECK(site != MAP_FAILED);
	memcpy(site, original, sizeof(original));
	CHECK(!mprotect(site, vm_page_size, PROT_READ | PROT_EXEC));
	call = ptrauth_sign_unauthenticated((void *)site,
	                                    ptrauth_key_function_pointer, 0);
	CHECK(!mak4_menu_status_hooked(site) &&
	      !mak4_menu_status_hook(site, original, &state, patch) &&
	      mak4_menu_status_hook_owns(site));
	install_ctx();
	call(space);
	CHECK(state.contexts == 1 && calls == 1);
	CHECK(!mak4_menu_status_hook(site, original, &state, patch));
	install_ctx();
	call(space);
	CHECK(state.contexts == 2 && calls == 2);
	patch(site, original, 4);
	CHECK(!mak4_menu_status_hooked(site) &&
	      !memcmp(site, original, sizeof(original)));
	call(space);
	CHECK(space[0] == 3 && calls == 2 && state.contexts == 2 &&
	      !munmap(site, vm_page_size));
	puts("PASS: authenticated rebuild precedes status policy; "
	     "reinstall and restore preserve execution");
	return 0;
}
