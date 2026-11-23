/*
 * Dock __DATA_CONST,__auth_got slots reject vm_protect/mach_vm_remap.
 * Redirect each slot's 16-byte __TEXT,__auth_stubs trampoline via mak4_code_page_patch.
 */
#include <mach-o/dyld.h>
#include <mach-o/getsect.h>
#include <mach-o/loader.h>
#include <mach/mach.h>
#include <ptrauth.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "../menubar/code-page.h"
#include "import-page.h"

struct patched_stub { void **slot; uint32_t *stub, saved[4]; };
static struct patched_stub patched_stubs[32];

static struct patched_stub *
find_patched(void **slot)
{
	for (size_t i = 0; i < sizeof(patched_stubs) / sizeof(*patched_stubs); i++)
		if (patched_stubs[i].slot == slot)
			return &patched_stubs[i];
	return NULL;
}

void **
import_page_find_slot(void *target)
{
	const struct mach_header_64 *header = (const struct mach_header_64 *)_dyld_get_image_header(0);
	unsigned long size = 0;
	void **section = header ? (void **)getsectiondata(header, "__DATA_CONST", "__auth_got", &size) : NULL;
	void *wanted = ptrauth_strip(target, ptrauth_key_asia);
	if (!section)
		return NULL;
	for (unsigned long i = 0; i < size / sizeof(*section); i++)
		if (ptrauth_strip(section[i], ptrauth_key_asia) == wanted)
			return &section[i];
	return NULL;
}

static uint32_t *
find_auth_stub(void **slot)
{
	const struct mach_header_64 *header = (const struct mach_header_64 *)_dyld_get_image_header(0);
	unsigned long size = 0;
	uint32_t *stubs = header ? (uint32_t *)getsectiondata(header, "__TEXT", "__auth_stubs", &size) : NULL;
	if (!stubs)
		return NULL;
	for (unsigned long i = 0; i + 4 <= size / sizeof(*stubs); i += 4) {
		uint32_t *stub = stubs + i;
		uint64_t imm;
		uintptr_t page;
		if ((stub[0] & 0x9f00001fU) != 0x90000011U || (stub[1] & 0xffc003ffU) != 0x91000231U ||
		    stub[2] != 0xf9400230U || stub[3] != 0xd71f0a11U)
			continue;
		imm = (((uint64_t)(stub[0] >> 5) & 0x7ffffU) << 2) | ((stub[0] >> 29) & 0x3U);
		if (imm & (1ULL << 20))
			imm |= ~0x1fffffULL;
		page = ((uintptr_t)stub & ~(uintptr_t)0xfff) + (uintptr_t)(imm << 12);
		if (page + ((stub[1] >> 10) & 0xfffU) == (uintptr_t)slot)
			return stub;
	}
	return NULL;
}

static kern_return_t
patch_stub(uint32_t *stub, const uint32_t words[4])
{
	size_t first = (vm_page_size - ((uintptr_t)stub & (vm_page_size - 1))) / sizeof(*words);
	int kerr = 0;
	if (first >= 4)
		return mak4_code_page_patch(stub, words, 4, &kerr) ? (kerr ? (kern_return_t)kerr : KERN_PROTECTION_FAILURE) : KERN_SUCCESS;
	if (mak4_code_page_patch(stub, words, first, &kerr) || mak4_code_page_patch(stub + first, words + first, 4 - first, &kerr))
		return kerr ? (kern_return_t)kerr : KERN_PROTECTION_FAILURE;
	return KERN_SUCCESS;
}

static kern_return_t
write_stub_jump(uint32_t *stub, void *value)
{
	uintptr_t dest = (uintptr_t)ptrauth_strip(value, ptrauth_key_asia);
	uint32_t jump[4] = { mak4_code_jump[0], mak4_code_jump[1] };
	memcpy(&jump[2], &dest, sizeof(dest));
	return patch_stub(stub, jump);
}

kern_return_t
import_page_write(void **slot, void *value)
{
	struct patched_stub *entry = find_patched(slot);
	uint32_t *stub;
	kern_return_t kr;

	if (entry) {
		if (*slot != value)
			return write_stub_jump(entry->stub, value);
		if ((kr = patch_stub(entry->stub, entry->saved)) == KERN_SUCCESS)
			entry->slot = NULL;
		return kr;
	}
	if (*slot == value)
		return KERN_SUCCESS;
	if (!(entry = find_patched(NULL)))
		return KERN_RESOURCE_SHORTAGE;
	if (!(stub = find_auth_stub(slot)))
		return KERN_INVALID_ADDRESS;
	memcpy(entry->saved, stub, sizeof(entry->saved));
	if ((kr = write_stub_jump(stub, value)) != KERN_SUCCESS)
		return kr;
	entry->slot = slot;
	entry->stub = stub;
	return KERN_SUCCESS;
}

kern_return_t
import_page_redirect(void **slot, void *replacement, void **saved_out)
{
	void *signed_val;
	if (saved_out)
		*saved_out = *slot;
	signed_val = ptrauth_sign_unauthenticated(ptrauth_strip(replacement, ptrauth_key_asia), ptrauth_key_asia, slot);
	return import_page_write(slot, signed_val);
}
