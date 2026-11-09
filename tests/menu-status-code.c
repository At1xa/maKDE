#include <mach/mach.h>
#include <ptrauth.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#include "../src/menubar/code-page.h"
#include "../src/menubar/menu-status.h"
#include "../src/menubar/menu-status-code.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: failed %s\n", __FILE__, __LINE__, #x); \
    exit(1); \
} } while (0)

static uint32_t space[0x140 / sizeof(uint32_t)];
static unsigned calls;

static void
patch(uint32_t *site, const uint32_t *words, size_t count)
{
	CHECK(!mak4_code_page_patch(site, words, count, NULL));
}

static uint32_t
front(void *value)
{
	CHECK(value == space && space[0] == ++calls);
	return 7;
}

static void *
info(uint32_t connection, void *value)
{
	CHECK(connection == 7 && value == space);
	return NULL;
}

static void
update(uint32_t connection, void *value, void *bar, double shown)
{
	CHECK(connection == 7 && value == space && !bar && !shown);
}

static void
assign(void *value)
{
	CHECK(value == space);
}

int
main(void)
{
	/* pacibsp; ldr w8,[x0]; add w8,w8,#1; str w8,[x0]; retab. */
	const uint32_t original[] = {
		0xd503237f, 0xb9400008, 0x11000508, 0xb9000008, 0xd65f0fff
	};
	struct mak4_menu_status state = {
		front, info, update, assign, NULL, 1, 0, NULL, 0
	};
	uint32_t *site;
	void (*call)(void *);

	site = mmap(NULL, vm_page_size, PROT_READ | PROT_WRITE,
	    MAP_PRIVATE | MAP_ANON, -1, 0);
	CHECK(site != MAP_FAILED);
	memcpy(site, original, sizeof(original));
	CHECK(!mprotect(site, vm_page_size, PROT_READ | PROT_EXEC));
	call = ptrauth_sign_unauthenticated((void *)site,
	    ptrauth_key_function_pointer, 0);
	CHECK(!mak4_menu_status_hooked(site));
	CHECK(!mak4_menu_status_hook(site, original, &state, patch));
	CHECK(mak4_menu_status_hook_owns(site));
	call(space);
	CHECK(state.updates == 1 && calls == 1);
	CHECK(!mak4_menu_status_hook(site, original, &state, patch));
	call(space);
	CHECK(state.updates == 2 && calls == 2);
	patch(site, original, 4);
	CHECK(!mak4_menu_status_hooked(site));
	CHECK(!memcmp(site, original, sizeof(original)));
	call(space);
	CHECK(space[0] == 3 && calls == 2 && state.updates == 2);
	CHECK(!munmap(site, vm_page_size));
	puts("PASS: authenticated rebuild precedes status policy; "
	    "reinstall and restore preserve execution");
	return 0;
}
