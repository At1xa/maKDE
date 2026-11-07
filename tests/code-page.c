#include <libkern/OSCacheControl.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <ptrauth.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#include "../src/menubar/code-page.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: failed %s\n", __FILE__, __LINE__, #x); \
    exit(1); \
} } while (0)

static void
executable(void *page)
{
	vm_region_basic_info_data_64_t info;
	mach_msg_type_number_t count = VM_REGION_BASIC_INFO_COUNT_64;
	mach_vm_address_t address = (mach_vm_address_t)page;
	mach_vm_size_t size;
	mach_port_t object;

	CHECK(mach_vm_region(mach_task_self(), &address, &size,
	    VM_REGION_BASIC_INFO_64, (vm_region_info_t)&info, &count,
	    &object) == KERN_SUCCESS);
	CHECK(info.protection == (VM_PROT_READ | VM_PROT_EXECUTE));
	if (MACH_PORT_VALID(object))
		mach_port_deallocate(mach_task_self(), object);
}

int
main(void)
{
	const uint32_t original[] = {0x52800540, 0xd65f03c0};
	const uint32_t replacement = 0x528000e0;
	unsigned char *page, *expected;
	uint32_t *entry;
	int (*call)(void);
	int code = 123;

	page = mmap(NULL, vm_page_size, PROT_READ | PROT_WRITE,
	    MAP_PRIVATE | MAP_ANON, -1, 0);
	CHECK(page != MAP_FAILED);
	expected = malloc(vm_page_size);
	CHECK(expected);
	memset(page, 0xa5, vm_page_size);
	entry = (uint32_t *)(page + 0x40);
	memcpy(entry, original, sizeof(original));
	memcpy(expected, page, vm_page_size);
	sys_icache_invalidate(page, vm_page_size);
	CHECK(!mprotect(page, vm_page_size, PROT_READ | PROT_EXEC));
	call = ptrauth_sign_unauthenticated((void *)entry,
	    ptrauth_key_function_pointer, 0);
	CHECK(call() == 42);
	CHECK(!mak4_code_page_patch(entry, &replacement, 1, &code));
	CHECK(!code && call() == 7);
	memcpy(expected + 0x40, &replacement, sizeof(replacement));
	CHECK(!memcmp(page, expected, vm_page_size));
	executable(page);
	CHECK(!mak4_code_page_patch(entry, &replacement, 1, &code));
	CHECK(mak4_code_page_patch((uint32_t *)(page + vm_page_size - 4),
	    original, 2, &code));
	CHECK(mak4_code_page_patch(entry, original, SIZE_MAX, &code));
	CHECK(mak4_code_page_patch((uint32_t *)(page + 1), original, 1,
	    &code));
	CHECK(!memcmp(page, expected, vm_page_size) && !code);
	CHECK(!mak4_code_page_patch(NULL, NULL, 0, &code));
	CHECK(mak4_code_page_patch(NULL, original, 1, &code));
	CHECK(!mak4_code_page_patch(entry, original, 2, &code));
	CHECK(call() == 42);
	memcpy(expected + 0x40, original, sizeof(original));
	CHECK(!memcmp(page, expected, vm_page_size));
	executable(page);
	CHECK(!munmap(page, vm_page_size));
	free(expected);
	puts("PASS: executable page replacement, bounds and restoration");
	return 0;
}
