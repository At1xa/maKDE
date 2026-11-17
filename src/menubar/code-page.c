#include <libkern/OSCacheControl.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <ptrauth.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>

#include "code-page.h"

/* ldr x16, #8; br x16: jump to the 64-bit address that follows. */
static const uint32_t mkd_code_jump[] = { 0x58000050, 0xd61f0200 };

const char *
mkd_code_page_patch(uint32_t *target, const uint32_t *words, size_t count,
                    int *kernel_error)
{
	uintptr_t page, offset;
	size_t size;
	void *copy;
	mach_vm_address_t address;
	vm_prot_t current = 0, maximum = 0;
	kern_return_t result;

	if (kernel_error)
		*kernel_error = 0;
	if (!count)
		return NULL;
	if (!target || !words || (uintptr_t)target % sizeof(*target))
		return "Invalid SkyLight patch address";
	page = (uintptr_t)target & ~(uintptr_t)(vm_page_size - 1);
	offset = (uintptr_t)target - page;
	if (count > (vm_page_size - offset) / sizeof(*words))
		return "SkyLight patch crosses a page";
	size = count * sizeof(*words);
	if (!memcmp(target, words, size))
		return NULL;
	copy = mmap(NULL, vm_page_size, PROT_READ | PROT_WRITE,
	            MAP_PRIVATE | MAP_ANON, -1, 0);
	if (copy == MAP_FAILED)
		return "Cannot allocate a SkyLight page copy";
	memcpy(copy, (void *)page, vm_page_size);
	memcpy((char *)copy + offset, words, size);
	if (mprotect(copy, vm_page_size, PROT_READ | PROT_EXEC)) {
		munmap(copy, vm_page_size);
		return "SkyLight page copy cannot be executable";
	}
	sys_icache_invalidate(copy, vm_page_size);
	/* Replace the mapping under the VM map lock; callers run on the
	 * WindowServer main queue, outside the page being replaced. */
	address = page;
	result = mach_vm_remap(mach_task_self(), &address, vm_page_size, 0,
	                       VM_FLAGS_FIXED | VM_FLAGS_OVERWRITE,
	                       mach_task_self(), (mach_vm_address_t)copy, 0,
	                       &current, &maximum, VM_INHERIT_NONE);
	if (result == KERN_SUCCESS)
		sys_icache_invalidate((void *)page, vm_page_size);
	munmap(copy, vm_page_size);
	if (result != KERN_SUCCESS) {
		if (kernel_error)
			*kernel_error = result;
		return "SkyLight page remap failed";
	}
	return memcmp(target, words, size) ?
	               "SkyLight code page did not change" :
	               NULL;
}

/*
 * Four original instructions, then a jump to next, on a fresh executable
 * page. Returns 0 or a MKD_CONTINUATION_ error; callers word it.
 */
int
mkd_code_page_continuation(const uint32_t original[4], uintptr_t next,
                            void **page)
{
	uint32_t *words;
	void *copy;

	copy = mmap(NULL, vm_page_size, PROT_READ | PROT_WRITE,
	            MAP_PRIVATE | MAP_ANON, -1, 0);
	if (copy == MAP_FAILED)
		return MKD_CONTINUATION_ALLOC;
	words = copy;
	memcpy(words, original, 4 * sizeof(*words));
	memcpy(words + 4, mkd_code_jump, sizeof(mkd_code_jump));
	memcpy(words + 6, &next, sizeof(next));
	if (mprotect(copy, vm_page_size, PROT_READ | PROT_EXEC)) {
		munmap(copy, vm_page_size);
		return MKD_CONTINUATION_EXEC;
	}
	sys_icache_invalidate(copy, vm_page_size);
	*page = copy;
	return 0;
}

void *
mkd_code_sign_fn(const void *fn)
{
	return fn ? ptrauth_sign_unauthenticated(
			    (void *)fn, ptrauth_key_function_pointer, 0) :
	            NULL;
}

void
mkd_code_jump_words(uint32_t out[4], const void *fn)
{
	uintptr_t addr = (uintptr_t)ptrauth_strip(
		(void *)fn, ptrauth_key_function_pointer);

	out[0] = mkd_code_jump[0];
	out[1] = mkd_code_jump[1];
	memcpy(out + 2, &addr, sizeof(addr));
}

int
mkd_code_is_jump(const uint32_t *site)
{
	return site && !memcmp(site, mkd_code_jump, sizeof(mkd_code_jump));
}

int
mkd_code_jumps_to(const uint32_t *site, const void *fn)
{
	uint32_t words[4];

	if (!site || !fn)
		return 0;
	mkd_code_jump_words(words, fn);
	return !memcmp(site, words, sizeof(words));
}

const char *
mkd_code_continuation_err(const uint32_t orig[4], uintptr_t next, void **page,
                           const char *who)
{
	static char buf[96];
	int err = mkd_code_page_continuation(orig, next, page);

	if (!err)
		return NULL;
	if (!who || !*who)
		who = "code";
	snprintf(buf, sizeof(buf),
	         err == MKD_CONTINUATION_ALLOC ?
	                 "Cannot allocate a %s continuation" :
	                 "%s continuation cannot be executable",
	         who);
	return buf;
}

void
mkd_code_page_free(void **page)
{
	if (page && *page) {
		munmap(*page, vm_page_size);
		*page = NULL;
	}
}
