#include <CoreGraphics/CoreGraphics.h>
#include <dlfcn.h>
#include <libkern/OSCacheControl.h>
#include <mach/mach.h>
#include <ptrauth.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#include "../src/menubar/code-page.h"
#include "../src/menubar/companion-policy.h"
#include "../src/menubar/image-uuid.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: failed %s\n", __FILE__, __LINE__, #x); \
    exit(1); \
} } while (0)

extern unsigned select_policy(void *, void *, void *);
__asm__(".text\n.p2align 2\n_select_policy:\n"
    "stp x20,x22,[sp,#-48]!\nstp x23,x30,[sp,#16]\n"
    "mov x20,x0\nmov x22,x1\nmov w23,#1\nblr x2\n"
    "ldp x23,x30,[sp,#16]\nldp x20,x22,[sp],#48\nret\n");

static void
patch(uint32_t *site, const uint32_t *words, size_t count)
{
	int code;

	CHECK(!mak4_code_page_patch(site, words, count, &code));
}

static unsigned
selection(intptr_t slide, uint32_t appearance, void *context)
{
	unsigned char space[0x140] = {0}, info[32] = {0};
	uint32_t dark = 11, light = 22;
	uint32_t *code;
	unsigned result;

	memcpy(space + 0xa4, &appearance, sizeof(appearance));
	memcpy(space + 0xc8, &context, sizeof(context));
	memcpy(info + 16, &dark, sizeof(dark));
	memcpy(info + 20, &light, sizeof(light));
	code = mmap(NULL, vm_page_size, PROT_READ | PROT_WRITE,
	    MAP_PRIVATE | MAP_ANON, -1, 0);
	CHECK(code != MAP_FAILED);
	/* Native selection through ldr w8,[x8], then return w8. */
	memcpy(code, (void *)(slide + 0x185cf8918), 12 * sizeof(*code));
	code[12] = 0x2a0803e0;
	code[13] = 0xd65f03c0;
	CHECK(!mprotect(code, vm_page_size, PROT_READ | PROT_EXEC));
	sys_icache_invalidate(code, vm_page_size);
	result = select_policy(space, info, code);
	CHECK(!munmap(code, vm_page_size));
	return result;
}

int
main(void)
{
	const uint8_t uuid[] = {
		0x99, 0x5b, 0xcb, 0xdd, 0x56, 0x56, 0x3d, 0x16,
		0xbf, 0xa1, 0x0a, 0xb3, 0x57, 0xc2, 0xa1, 0x3e
	};
	void *anchor = dlsym(RTLD_DEFAULT, "SLSGetDisplayMenubarHeight");
	unsigned char context[0x78] = {0}, *saved;
	void *page, *inaccessible;
	intptr_t slide;

	CHECK(mak4_symbol_uuid(anchor, uuid));
	slide = (intptr_t)ptrauth_strip(anchor,
	    ptrauth_key_function_pointer) - 0x185eac5bc;
	page = (void *)((slide + 0x185cf8918) & ~(vm_page_size - 1));
	saved = malloc(vm_page_size);
	CHECK(saved);
	memcpy(saved, page, vm_page_size);
	CHECK(selection(slide, 1, NULL) == 22);
	context[0x71] = 1;
	CHECK(selection(slide, 0, context) == 11);
	inaccessible = mmap(NULL, vm_page_size, PROT_NONE,
	    MAP_PRIVATE | MAP_ANON, -1, 0);
	CHECK(inaccessible != MAP_FAILED);
	CHECK(mak4_companion_policy(slide, 1, patch));
	CHECK(selection(slide, 0, inaccessible) == 22);
	CHECK(selection(slide, 1, inaccessible) == 11);
	CHECK(mak4_companion_policy(slide, 1, patch));
	CHECK(selection(slide, 1, NULL) == 11);
	CHECK(mak4_companion_policy(slide, 0, patch));
	CHECK(!memcmp(saved, page, vm_page_size));
	CHECK(selection(slide, 1, NULL) == 22);
	CHECK(!munmap(inaccessible, vm_page_size));
	free(saved);
	puts("PASS: retired reveal selects the Space's light/dark policy "
	    "without a context; restoration recovers every native page byte");
	return 0;
}
