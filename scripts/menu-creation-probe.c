#include <CoreGraphics/CoreGraphics.h>
#include <dlfcn.h>
#include <libkern/OSCacheControl.h>
#include <mach-o/loader.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <ptrauth.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#include "../src/menubar/skylight-build.h"

int
main(void)
{
	static const uint32_t original[] = { 0x52830283, 0x94038f70,
	                                     0xaa0003fc, 0xb4000073 };
	void *symbol = dlsym(RTLD_DEFAULT, "SLSGetDisplayMenubarHeight");
	intptr_t slide;
	uintptr_t site, page;
	uint8_t *saved;
	void *copy;
	uint32_t substitute = 0xd2800000;
	mach_vm_address_t target;
	vm_prot_t current = 0, maximum = 0;
	kern_return_t result;
	int same;

	if (!mak4_skylight_build(symbol)) {
		puts("FAIL: UUID");
		return 2;
	}
	slide = (intptr_t)ptrauth_strip(symbol, ptrauth_key_function_pointer) -
	        0x185eac5bc;
	site = (uintptr_t)(slide + 0x185cf6ba0);
	page = site & ~((uintptr_t)vm_page_size - 1);
	if (memcmp((void *)(site - 4), original, sizeof(original))) {
		puts("FAIL: instructions");
		return 2;
	}
	saved = malloc(vm_page_size);
	if (!saved)
		return 2;
	memcpy(saved, (void *)page, vm_page_size);
	copy = mmap(NULL, vm_page_size, PROT_READ | PROT_WRITE,
	            MAP_PRIVATE | MAP_ANON, -1, 0);
	if (copy == MAP_FAILED) {
		free(saved);
		return 2;
	}
	memcpy(copy, saved, vm_page_size);
	memcpy((char *)copy + site - page, &substitute, sizeof(substitute));
	if (mprotect(copy, vm_page_size, PROT_READ | PROT_EXEC)) {
		perror("mprotect");
		free(saved);
		return 2;
	}
	sys_icache_invalidate(copy, vm_page_size);
	target = page;
	result = mach_vm_remap(mach_task_self(), &target, vm_page_size, 0,
	                       VM_FLAGS_FIXED | VM_FLAGS_OVERWRITE,
	                       mach_task_self(), (mach_vm_address_t)copy, 0,
	                       &current, &maximum, VM_INHERIT_NONE);
	if (result != KERN_SUCCESS) {
		printf("remap=%d\n", result);
		free(saved);
		return 2;
	}
	sys_icache_invalidate((void *)page, vm_page_size);
	memcpy(saved + site - page, &substitute, sizeof(substitute));
	same = !memcmp((void *)page, saved, vm_page_size);
	free(saved);
	printf("own-process Skylight page: same=%d protection=%d maximum=%d; "
	       "modified call not executed\n",
	       same, current, maximum);
	return same ? 0 : 1;
}
