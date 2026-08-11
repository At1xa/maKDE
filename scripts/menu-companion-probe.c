/* Own-process check of fullscreen companion placement and policy patch. */
#include <CoreGraphics/CoreGraphics.h>
#include <libkern/OSCacheControl.h>
#include <mach/mach.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#include "../src/menubar/companion-code.h"
#include "../src/menubar/companion-trace.h"
#include "../src/menubar/companions.h"
#include "../src/menubar/reveal-notice.h"
#include "../src/menubar/server-companions.h"
#include "../src/menubar/server-outputs.h"
#include "../src/menubar/server-skylight.h"

extern unsigned run_policy(void *, void *);
__asm__(".text\n.p2align 2\n_run_policy:\n"
    "stp x20,x30,[sp,#-16]!\nmov x20,x0\nblr x1\n"
    "ldp x20,x30,[sp],#16\nret\n");

static void *seen_space;
static double seen_reveal;
static int calls;

static int
policy(intptr_t slide, unsigned expected)
{
	unsigned char space[0x100] __attribute__((aligned(16)));
	void *memory, *self = space;
	uint32_t *words;
	int ok;

	memory = mmap(NULL, vm_page_size, PROT_READ | PROT_WRITE,
	    MAP_PRIVATE | MAP_ANON, -1, 0);
	if (memory == MAP_FAILED)
		return 0;
	words = memory;
	memcpy(words, (const void *)(slide + 0x185cf8910), 8);
	words[2] = 0x52800020;
	words[3] = 0xd65f03c0;
	words[15] = 0x52800000;
	words[16] = 0xd65f03c0;
	memset(space, 0, sizeof(space));
	ok = mprotect(memory, vm_page_size, PROT_READ | PROT_EXEC) == 0;
	if (ok) {
		sys_icache_invalidate(memory, vm_page_size);
		ok = run_policy(space, memory) == expected;
	}
	memcpy(space + 0x60, &self, sizeof(self));
	if (ok)
		ok = run_policy(space, memory) == 1;
	munmap(memory, vm_page_size);
	return ok;
}

static void
record(void *space, unsigned conn, double reveal)
{
	(void)conn;
	seen_space = space;
	seen_reveal = reveal;
	++calls;
}

static double
fixture_reveal(void *space)
{
	double value;

	memcpy(&value, (unsigned char *)space + 0x80, sizeof(value));
	return value;
}

static int
call_reposition(CGRect (*reposition)(void *, unsigned, double, double *),
    void *space, double reveal)
{
	double travel = 42;
	CGRect r;

	calls = 0;
	seen_space = NULL;
	if (space)
		memcpy((unsigned char *)space + 0x80, &reveal, sizeof(reveal));
	r = reposition(space, 7, reveal, &travel);
	return CGRectEqualToRect(r, CGRectZero) && travel == 42;
}

int
main(void)
{
	const struct mak4_skylight_routine reposition_fn = {
		0x185cf94cc, {0xd503237f, 0xd10603ff, 0x6d0e3bef, 0x6d0f33ed}
	};
	unsigned char space[0x200] __attribute__((aligned(16)));
	const char *error = NULL;
	intptr_t slide = mak4_skylight_slide();
	uint32_t *block;
	CGRect (*reposition)(void *, unsigned, double, double *);
	uintptr_t page;
	uint8_t *original;

	if (!slide || !(block = mak4_companion_site(slide))) {
		puts("FAIL: SkyLight companion site not admitted");
		return 2;
	}
	if (!policy(slide, 0)) {
		puts("FAIL: native missing-output branch");
		return 1;
	}
	if (*(const CGRect **)(0x1ed552a70 + slide) != &CGRectZero) {
		puts("FAIL: null block's rect is not CGRectZero");
		return 1;
	}
	if (!(reposition = mak4_skylight_resolve(&reposition_fn, &error))) {
		printf("FAIL: %s\n", error);
		return 2;
	}
	page = (uintptr_t)block & ~(uintptr_t)(vm_page_size - 1);
	if (!(original = malloc(vm_page_size)))
		return 2;
	memcpy(original, (void *)page, vm_page_size);
	memset(space, 0, sizeof(space));
	mak4_server_companions_set_place(record);
	mak4_server_patch_clear();
	error = mak4_server_companions_install(mak4_server_patch, 0);
	if (!error)
		error = mak4_server_patch_error();
	if (error) {
		printf("FAIL: %s\n", error);
		free(original);
		return 2;
	}
	mak4_server_companions_state()->native.reveal = fixture_reveal;
	if (!policy(slide, 1)) {
		puts("FAIL: retired output still forces hidden companions");
		free(original);
		return 1;
	}
	if (!mak4_server_companions_installed()) {
		puts("FAIL: null block not patched");
		free(original);
		return 1;
	}
	if (!call_reposition(reposition, space, 0.25) || calls != 1 ||
	    seen_space != space || seen_reveal != 0.25) {
		puts("FAIL: patched null path");
		free(original);
		return 1;
	}
	if (!call_reposition(reposition, NULL, 0.5) || calls) {
		puts("FAIL: patched null-Space path");
		free(original);
		return 1;
	}
	puts("PASS: patched null block places for the Space and returns the "
	    "native rect through the epilogue");
	mak4_server_patch_clear();
	error = mak4_server_companions_install(mak4_server_patch, 0);
	if (!error)
		error = mak4_server_patch_error();
	if (error) {
		printf("FAIL: %s\n", error);
		free(original);
		return 2;
	}
	mak4_server_companions_state()->native.reveal = fixture_reveal;
	if (!call_reposition(reposition, space, 1) || calls != 1) {
		puts("FAIL: repeated install");
		free(original);
		return 1;
	}
	mak4_server_patch_clear();
	error = mak4_server_companions_remove(mak4_server_patch);
	if (!error)
		error = mak4_server_patch_error();
	if (error) {
		printf("FAIL: %s\n", error);
		free(original);
		return 2;
	}
	if (!policy(slide, 0)) {
		puts("FAIL: native missing-output branch not restored");
		free(original);
		return 1;
	}
	if (mak4_server_companions_installed() ||
	    memcmp(original, (void *)page, vm_page_size)) {
		puts("FAIL: restored page differs");
		free(original);
		return 1;
	}
	if (!call_reposition(reposition, space, 0.25) || calls) {
		puts("FAIL: restored null path");
		free(original);
		return 1;
	}
	free(original);
	puts("PASS: restored page matches the original bytes and executes");
	return 0;
}
