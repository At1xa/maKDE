/*
 * The Dock's __DATA_CONST rejects vm_protect, including VM_PROT_COPY. On
 * macOS 27 (TPRO/permanent __DATA_CONST), mach_vm_remap also returns
 * KERN_PROTECTION_FAILURE, so we fall back to patching the 16-byte
 * __TEXT,__auth_stubs trampoline via mak4_code_page_patch.
 */
#include <mach-o/dyld.h>
#include <mach-o/getsect.h>
#include <mach-o/loader.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <ptrauth.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <sys/mman.h>

#include "../menubar/code-page.h"
#include "import-page.h"

struct patched_stub {
	void **slot;
	uint32_t *stub;
	uint32_t saved[4];
};

static struct patched_stub patched_stubs[32];

static struct patched_stub *
find_patched(void **slot)
{
	size_t i;

	for (i = 0; i < sizeof(patched_stubs) / sizeof(*patched_stubs); i++)
		if (patched_stubs[i].slot == slot)
			return &patched_stubs[i];
	return NULL;
}

static uint32_t *
find_auth_stub(void **slot)
{
	const struct mach_header_64 *header;
	unsigned long size = 0, i;
	uint32_t *stubs, *stub;
	uint64_t imm;
	uintptr_t page, target;

	header = (const struct mach_header_64 *)_dyld_get_image_header(0);
	if (!header)
		return NULL;
	stubs = (uint32_t *)getsectiondata(header, "__TEXT", "__auth_stubs",
	    &size);
	if (!stubs)
		return NULL;
	for (i = 0; i + 4 <= size / sizeof(*stubs); i += 4) {
		stub = stubs + i;
		if ((stub[0] & 0x9f00001fU) != 0x90000011U ||
		    (stub[1] & 0xffc003ffU) != 0x91000231U ||
		    stub[2] != 0xf9400230U ||
		    stub[3] != 0xd71f0a11U)
			continue;
		imm = (((uint64_t)(stub[0] >> 5) & 0x7ffffU) << 2) |
		    ((stub[0] >> 29) & 0x3U);
		if (imm & (1ULL << 20))
			imm |= ~0x1fffffULL;
		page = ((uintptr_t)stub & ~(uintptr_t)0xfff) +
		    (uintptr_t)(imm << 12);
		target = page + ((stub[1] >> 10) & 0xfffU);
		if (target == (uintptr_t)slot)
			return stub;
	}
	return NULL;
}

static kern_return_t
patch_stub(uint32_t *stub, const uint32_t words[4])
{
	uintptr_t offset = (uintptr_t)stub & (vm_page_size - 1);
	size_t first = (vm_page_size - offset) / sizeof(*words);
	int kerr = 0;

	if (first >= 4) {
		if (mak4_code_page_patch(stub, words, 4, &kerr))
			return kerr ? (kern_return_t)kerr :
			    KERN_PROTECTION_FAILURE;
		return KERN_SUCCESS;
	}
	if (mak4_code_page_patch(stub, words, first, &kerr))
		return kerr ? (kern_return_t)kerr : KERN_PROTECTION_FAILURE;
	if (mak4_code_page_patch(stub + first, words + first, 4 - first, &kerr))
		return kerr ? (kern_return_t)kerr : KERN_PROTECTION_FAILURE;
	return KERN_SUCCESS;
}

static kern_return_t
write_stub_jump(uint32_t *stub, void *value)
{
	uintptr_t dest = (uintptr_t)ptrauth_strip(value, ptrauth_key_asia);
	uint32_t jump[4];

	jump[0] = mak4_code_jump[0];
	jump[1] = mak4_code_jump[1];
	memcpy(&jump[2], &dest, sizeof(dest));
	return patch_stub(stub, jump);
}

static kern_return_t
stub_fallback(void **slot, void *value, kern_return_t fallback_error)
{
	struct patched_stub *entry = NULL;
	uint32_t *stub;
	kern_return_t result;
	size_t i;

	if (*slot == value)
		return KERN_SUCCESS;
	for (i = 0; i < sizeof(patched_stubs) / sizeof(*patched_stubs); i++)
		if (!patched_stubs[i].slot) {
			entry = &patched_stubs[i];
			break;
		}
	if (!entry)
		return KERN_RESOURCE_SHORTAGE;
	stub = find_auth_stub(slot);
	if (!stub)
		return fallback_error;
	memcpy(entry->saved, stub, sizeof(entry->saved));
	result = write_stub_jump(stub, value);
	if (result != KERN_SUCCESS)
		return result;
	entry->slot = slot;
	entry->stub = stub;
	return KERN_SUCCESS;
}

kern_return_t
import_page_write(void **slot, void *value)
{
	struct patched_stub *entry;
	mach_vm_address_t address, page;
	vm_prot_t current = 0, maximum = 0;
	kern_return_t result = KERN_PROTECTION_FAILURE;
	void *copy;

	entry = find_patched(slot);
	if (entry) {
		if (*slot == value) {
			result = patch_stub(entry->stub, entry->saved);
			if (result == KERN_SUCCESS)
				entry->slot = NULL;
			return result;
		}
		return write_stub_jump(entry->stub, value);
	}
	address = (mach_vm_address_t)slot;
	page = address & ~((mach_vm_address_t)vm_page_size - 1);
	if (mach_vm_protect(mach_task_self(), page, vm_page_size, FALSE,
	    VM_PROT_READ | VM_PROT_WRITE | VM_PROT_COPY) == KERN_SUCCESS) {
		*slot = value;
		mach_vm_protect(mach_task_self(), page, vm_page_size, FALSE,
		    VM_PROT_READ);
		return KERN_SUCCESS;
	}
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
	if (result != KERN_SUCCESS)
		return stub_fallback(slot, value, result);
	return result;
}
