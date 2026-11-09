/* Own-process check of the WindowServer output gate and C rebuild hook. */
#include <CoreGraphics/CoreGraphics.h>
#include <mach/mach.h>
#include <ptrauth.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/menubar/menu-status.h"
#include "../src/menubar/menu-status-code.h"
#include "../src/menubar/server-outputs.h"
#include "../src/menubar/server-skylight.h"

static int
guarded(void (*rebuild)(void *, void *, unsigned char, int))
{
	unsigned char space[0x200] __attribute__((aligned(16)));
	uintptr_t marker = 0x1234, after = 0;

	memset(space, 0, sizeof(space));
	space[0xb3] = 1;
	memcpy(space + 0x60, &marker, sizeof(marker));
	rebuild(space, NULL, 0, 0);
	memcpy(&after, space + 0x60, sizeof(after));
	return after == marker;
}

int
main(void)
{
	const struct mak4_skylight_routine rebuild_one = {
		0x185cf6a30, {0xd503237f, 0x6db63bef, 0x6d0133ed, 0x6d022beb}
	};
	const struct mak4_skylight_routine rebuild_passing = {
		0x185cf6614, {0xd503237f, 0xa9bc6ffc, 0xa90157f6, 0xa9024ff4}
	};
	const struct mak4_skylight_routine for_each_space = {
		0x185df9bf4, {0xd503237f, 0xd10303ff, 0x6d0823e9, 0xa90957f6}
	};
	const char *error = NULL;
	uint32_t *site, *entry;
	void (*rebuild)(void *, void *, unsigned char, int);
	uintptr_t page;
	uint8_t *original;
	struct mak4_menu_status state;

	if (!(site = mak4_server_outputs_site(&error)) ||
	    !mak4_skylight_resolve(&rebuild_passing, &error) ||
	    !mak4_skylight_resolve(&for_each_space, &error) ||
	    !(rebuild = mak4_skylight_resolve(&rebuild_one, &error))) {
		printf("FAIL: %s\n", error);
		return 2;
	}
	page = (uintptr_t)site & ~(uintptr_t)(vm_page_size - 1);
	entry = (uint32_t *)ptrauth_strip((void *)rebuild,
	    ptrauth_key_function_pointer);
	if (((uintptr_t)entry & ~(uintptr_t)(vm_page_size - 1)) != page) {
		puts("FAIL: rebuild entry is not on the gate page");
		return 2;
	}
	if (!(original = malloc(vm_page_size)))
		return 2;
	memcpy(original, (void *)page, vm_page_size);
	if ((error = mak4_server_outputs_write(MAK4_OUTPUT_RETIRED))) {
		printf("FAIL: %s\n", error);
		free(original);
		return 2;
	}
	if (mak4_server_outputs_gated(&error) != 1) {
		puts("FAIL: gate not applied");
		free(original);
		return 1;
	}
	if (!guarded(rebuild)) {
		puts("FAIL: gated page changed a guarded Space");
		free(original);
		return 1;
	}
	puts("PASS: gated SkyLight page executes in own process");
	if ((error = mak4_server_outputs_write(MAK4_OUTPUT_NATIVE))) {
		printf("FAIL: %s\n", error);
		free(original);
		return 2;
	}
	if (mak4_server_outputs_gated(&error) != 0 ||
	    memcmp(original, (void *)page, vm_page_size)) {
		puts("FAIL: restored page differs");
		free(original);
		return 1;
	}
	if (!guarded(rebuild)) {
		puts("FAIL: restored page changed a guarded Space");
		free(original);
		return 1;
	}
	puts("PASS: restored page matches the original bytes and executes");
	memset(&state, 0, sizeof(state));
	mak4_server_patch_clear();
	error = mak4_menu_status_hook(entry, rebuild_one.words, &state,
	    mak4_server_patch);
	if (!error)
		error = mak4_server_patch_error();
	if (error) {
		printf("FAIL: %s\n", error);
		free(original);
		return 2;
	}
	if (!mak4_menu_status_hook_owns(entry) || !guarded(rebuild)) {
		puts("FAIL: C rebuild hook changed a guarded Space");
		free(original);
		return 1;
	}
	mak4_server_patch_clear();
	mak4_server_patch(entry, rebuild_one.words, 4);
	if ((error = mak4_server_patch_error()) ||
	    memcmp(original, (void *)page, vm_page_size) ||
	    !guarded(rebuild)) {
		puts("FAIL: C rebuild hook did not restore");
		free(original);
		return 1;
	}
	free(original);
	puts("PASS: C hook executes the admitted native rebuild prologue and "
	    "restores its page");
	return 0;
}
