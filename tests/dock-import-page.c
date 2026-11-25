#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <mach-o/getsect.h>
#include <mach/mach_vm.h>
#include <ptrauth.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include "../src/dock/import-page.h"
#include "check.h"

__attribute__((noinline)) static pid_t
call_getppid(void)
{
	return getppid();
}

static pid_t
fake_getppid(void)
{
	return -4242;
}

static void **
find_got_slot(void *target)
{
	const struct mach_header_64 *header;
	unsigned long size = 0;
	void **section;
	void *wanted;
	unsigned long i;

	header = (const struct mach_header_64 *)_dyld_get_image_header(0);
	section = (void **)getsectiondata(header, "__DATA_CONST", "__auth_got",
	                                  &size);
	if (!section)
		return NULL;
	wanted = ptrauth_strip(target, ptrauth_key_asia);
	for (i = 0; i < size / sizeof(void *); i++) {
		if (ptrauth_strip(section[i], ptrauth_key_asia) == wanted)
			return &section[i];
	}
	return NULL;
}

static size_t
find_stub_offset(const uint32_t *stubs, unsigned long stub_size, void **slot)
{
	size_t i;

	for (i = 0; i + 4 <= stub_size / sizeof(uint32_t); i += 4) {
		const uint32_t *stub = stubs + i;
		uint64_t imm;
		uintptr_t page, target;

		if ((stub[0] & 0x9f00001fU) != 0x90000011U ||
		    (stub[1] & 0xffc003ffU) != 0x91000231U ||
		    stub[2] != 0xf9400230U || stub[3] != 0xd71f0a11U)
			continue;
		imm = (((uint64_t)(stub[0] >> 5) & 0x7ffffU) << 2) |
		      ((stub[0] >> 29) & 0x3U);
		if (imm & (1ULL << 20))
			imm |= ~0x1fffffULL;
		page = ((uintptr_t)stub & ~(uintptr_t)0xfff) +
		       (uintptr_t)(imm << 12);
		target = page + ((stub[1] >> 10) & 0xfffU);
		if (target == (uintptr_t)slot)
			return i * sizeof(uint32_t);
	}
	return SIZE_MAX;
}

int
main(void)
{
	void *target;
	void **slot;
	const struct mach_header_64 *header;
	unsigned long stub_size = 0, got_size = 0;
	const uint8_t *stubs, *got;
	size_t stub_offset;
	uint8_t *saved_stubs, *saved_got;
	void *saved_slot;
	pid_t real_ppid;
	void *signed_replacement;
	mach_vm_address_t region;
	mach_vm_size_t size = 0;
	vm_region_basic_info_data_64_t info = { 0 };
	mach_msg_type_number_t count = VM_REGION_BASIC_INFO_COUNT_64;
	mach_port_t object = MACH_PORT_NULL;
	kern_return_t result;
	void *anon;

	target = dlsym(RTLD_DEFAULT, "getppid");
	slot = target ? find_got_slot(target) : NULL;
	check_that(slot != NULL, "locate real __DATA_CONST,__auth_got slot");
	if (!slot)
		return check_finish("Dock import page");

	header = (const struct mach_header_64 *)_dyld_get_image_header(0);
	stubs = (const uint8_t *)getsectiondata(header, "__TEXT",
	                                        "__auth_stubs", &stub_size);
	got = (const uint8_t *)getsectiondata(header, "__DATA_CONST",
	                                      "__auth_got", &got_size);
	check_that(
		stubs && got && stub_size >= 16 && got_size >= sizeof(void *),
		"binary has __TEXT,__auth_stubs and __DATA_CONST,__auth_got");
	stub_offset =
		find_stub_offset((const uint32_t *)stubs, stub_size, slot);
	check_that(stub_offset != SIZE_MAX,
	           "locate matching __TEXT,__auth_stubs trampoline");

	saved_stubs = malloc(stub_size);
	saved_got = malloc(got_size);
	if (!saved_stubs || !saved_got)
		return 1;
	memcpy(saved_stubs, stubs, stub_size);
	memcpy(saved_got, got, got_size);
	saved_slot = *slot;
	real_ppid = call_getppid();

	signed_replacement = ptrauth_sign_unauthenticated(
		ptrauth_strip((void *)fake_getppid, ptrauth_key_asia),
		ptrauth_key_asia, slot);
	check_equal_ll(
		import_page_write(slot, signed_replacement), KERN_SUCCESS,
		"redirect real import via its __TEXT,__auth_stubs trampoline");
	check_equal_ll(
		call_getppid(), -4242,
		"redirected call reaches replacement through auth stub");
	check_that(memcmp(got, saved_got, got_size) == 0,
	           "__DATA_CONST,__auth_got remains unmodified");
	check_that(memcmp(stubs, saved_stubs, stub_offset) == 0 &&
	                   memcmp(stubs + stub_offset + 16,
	                          saved_stubs + stub_offset + 16,
	                          stub_size - stub_offset - 16) == 0,
	           "all neighboring auth stubs remain byte-identical");

	region = (mach_vm_address_t)slot;
	result = mach_vm_region(mach_task_self(), &region, &size,
	                        VM_REGION_BASIC_INFO_64,
	                        (vm_region_info_t)&info, &count, &object);
	check_equal_ll(result, KERN_SUCCESS, "query the __auth_got mapping");
	check_equal_ll(info.protection, VM_PROT_READ,
	               "__auth_got mapping stays read-only");
	if (object != MACH_PORT_NULL)
		mach_port_deallocate(mach_task_self(), object);

	region = (mach_vm_address_t)(stubs + stub_offset);
	size = 0;
	count = VM_REGION_BASIC_INFO_COUNT_64;
	object = MACH_PORT_NULL;
	result = mach_vm_region(mach_task_self(), &region, &size,
	                        VM_REGION_BASIC_INFO_64,
	                        (vm_region_info_t)&info, &count, &object);
	check_equal_ll(result, KERN_SUCCESS, "query the __auth_stubs mapping");
	check_equal_ll(info.protection, VM_PROT_READ | VM_PROT_EXECUTE,
	               "__auth_stubs mapping stays read-execute");
	if (object != MACH_PORT_NULL)
		mach_port_deallocate(mach_task_self(), object);

	check_equal_ll(import_page_write(slot, saved_slot), KERN_SUCCESS,
	               "restore the original auth stub");
	check_equal_ll(call_getppid(), real_ppid,
	               "restored import calls original target again");
	check_that(memcmp(stubs, saved_stubs, stub_size) == 0,
	           "restoration preserves the entire __TEXT,__auth_stubs "
	           "section");

	anon = mmap(NULL, vm_page_size, PROT_READ | PROT_WRITE,
	            MAP_PRIVATE | MAP_ANON, -1, 0);
	if (anon != MAP_FAILED) {
		void **anon_slot = (void **)anon;
		int a = 1, b = 2;

		*anon_slot = &a;
		mprotect(anon, vm_page_size, PROT_READ);
		check_equal_ll(import_page_write(anon_slot, &b),
		               KERN_INVALID_ADDRESS,
		               "reject unbacked slot without an auth stub");
		munmap(anon, vm_page_size);
	}
	free(saved_stubs);
	free(saved_got);
	return check_finish("Dock import page");
}
