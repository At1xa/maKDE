/*
 * The Dock's __DATA_CONST rejects vm_protect, including VM_PROT_COPY. A
 * read-only anonymous copy of the page is remapped at the same address, so
 * authenticated neighbouring slots keep their address discriminators.
 */
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <string.h>
#include <sys/mman.h>

#include "import-page.h"

kern_return_t
import_page_write(void **slot, void *value)
{
	mach_vm_address_t address, page;
	vm_prot_t current = 0, maximum = 0;
	kern_return_t result = KERN_PROTECTION_FAILURE;
	void *copy;

	address = (mach_vm_address_t)slot;
	page = address & ~((mach_vm_address_t)vm_page_size - 1);
	copy = mmap(NULL, vm_page_size, PROT_READ | PROT_WRITE,
	    MAP_PRIVATE | MAP_ANON, -1, 0);
	if (copy == MAP_FAILED)
		return KERN_RESOURCE_SHORTAGE;
	memcpy(copy, (void *)page, vm_page_size);
	memcpy((char *)copy + (address - page), &value, sizeof(value));
	if (mprotect(copy, vm_page_size, PROT_READ) == 0)
		result = mach_vm_remap(mach_task_self(), &page, vm_page_size, 0,
		    VM_FLAGS_FIXED | VM_FLAGS_OVERWRITE, mach_task_self(),
		    (mach_vm_address_t)copy, FALSE, &current, &maximum,
		    VM_INHERIT_NONE);
	munmap(copy, vm_page_size);
	return result;
}
