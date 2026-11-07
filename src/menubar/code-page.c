#include <libkern/OSCacheControl.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <sys/mman.h>

#include "code-page.h"

const char *
mak4_code_page_patch(uint32_t *target, const uint32_t *words, size_t count,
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
	    VM_FLAGS_FIXED | VM_FLAGS_OVERWRITE, mach_task_self(),
	    (mach_vm_address_t)copy, 0, &current, &maximum, VM_INHERIT_NONE);
	munmap(copy, vm_page_size);
	if (result != KERN_SUCCESS) {
		if (kernel_error)
			*kernel_error = result;
		return "SkyLight page remap failed";
	}
	sys_icache_invalidate((void *)page, vm_page_size);
	return memcmp(target, words, size) ?
	    "SkyLight code page did not change" : NULL;
}
