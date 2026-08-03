#include <CoreFoundation/CoreFoundation.h>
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

#include "../src/menubar/window-drag.h"

extern uintptr_t mak4_drag_resume;
CGRect dragprobe(CGRect rect);
void dragresume(void);
__asm__(
    ".text\n.p2align 2\n"
    "_dragprobe:\n"
    " stp x29,x30,[sp,#-48]!\n"
    " stp d8,d9,[sp,#16]\n"
    " stp d10,d11,[sp,#32]\n"
    " b _mak4_drag_entry\n"
    "_dragresume:\n"
    " fadd d11,d3,d0\n"
    " fmov d0,d10\n fmov d1,d9\n fmov d2,d8\n fmov d3,d11\n"
    " ldp d8,d9,[sp,#16]\n ldp d10,d11,[sp,#32]\n"
    " ldp x29,x30,[sp],#48\n ret\n");

static void
patch(uint32_t *target, const uint32_t *words, size_t count)
{
	uintptr_t page = (uintptr_t)target & ~(uintptr_t)(vm_page_size - 1);
	mach_vm_address_t address = page;
	vm_prot_t current, maximum;
	void *copy;

	copy = mmap(NULL, vm_page_size, PROT_READ | PROT_WRITE,
	    MAP_PRIVATE | MAP_ANON, -1, 0);
	if (copy == MAP_FAILED)
		abort();
	memcpy(copy, (void *)page, vm_page_size);
	memcpy((char *)copy + (uintptr_t)target - page, words, count * 4);
	if (mprotect(copy, vm_page_size, PROT_READ | PROT_EXEC))
		abort();
	sys_icache_invalidate(copy, vm_page_size);
	if (mach_vm_remap(mach_task_self(), &address, vm_page_size, 0,
	    VM_FLAGS_FIXED | VM_FLAGS_OVERWRITE, mach_task_self(),
	    (mach_vm_address_t)copy, 0, &current, &maximum,
	    VM_INHERIT_NONE) != KERN_SUCCESS)
		abort();
	sys_icache_invalidate((void *)page, vm_page_size);
	munmap(copy, vm_page_size);
}

int
main(void)
{
	const unsigned char uuid[] = {0x99,0x5b,0xcb,0xdd,0x56,0x56,0x3d,0x16,
	    0xbf,0xa1,0x0a,0xb3,0x57,0xc2,0xa1,0x3e};
	Dl_info info;
	const struct mach_header_64 *header;
	const struct load_command *command;
	const char *error;
	void *symbol, *library;
	intptr_t slide;
	uintptr_t page;
	unsigned char *saved;
	unsigned i;
	int admitted = 0, ok = 1;
	CGRect result;
	uint32_t previous[4];

	library = dlopen("/System/Library/PrivateFrameworks/SkyLight.framework/SkyLight", RTLD_NOW);
	symbol = library ? dlsym(library, "SLSGetDisplayMenubarHeight") : NULL;
	if (!symbol || !dladdr(symbol, &info))
		return 2;
	header = info.dli_fbase;
	command = (const void *)(header + 1);
	for (i = 0; i < header->ncmds; i++) {
		if (command->cmd == LC_UUID)
			admitted = !memcmp(((const struct uuid_command *)command)->uuid, uuid, 16);
		command = (const void *)((const char *)command + command->cmdsize);
	}
	if (!admitted)
		return 2;
	slide = (intptr_t)ptrauth_strip(symbol, ptrauth_key_function_pointer) - 0x185eac5bc;
	page = (0x185dca388 + slide) & ~(uintptr_t)(vm_page_size - 1);
	saved = malloc(vm_page_size);
	if (!saved)
		return 2;
	memcpy(saved, (void *)page, vm_page_size);
	for (i = 0; i < 3; i++) {
		error = mak4_window_drag_install(slide, i == 0 ? 48 : i == 1 ? 12 : 0, patch);
		if (error) {
			fprintf(stderr, "%s\n", error);
			return 1;
		}
		mak4_drag_resume = (uintptr_t)ptrauth_strip((void *)dragresume, ptrauth_key_function_pointer);
		result = dragprobe(CGRectMake(-1440, -900, 1440, 24));
		ok &= result.origin.x == -1440 && result.origin.y == -900 &&
		    result.size.width == 1440 && result.size.height == (i ? 25 : 49);
		ok &= mak4_window_drag_installed();
		result = dragprobe(CGRectMake(0, 0, 1440, 80));
		ok &= result.size.height == 81;
		if (i == 0) {
			memcpy(previous, (void *)(0x185dca388 + slide), sizeof(previous));
			previous[2] ^= 4;
			patch((uint32_t *)(0x185dca388 + slide), previous, 4);
			ok &= !mak4_window_drag_installed();
		}
	}
	mak4_window_drag_remove(patch);
	ok &= !mak4_window_drag_installed() && !memcmp(saved, (void *)page, vm_page_size);
	free(saved);
	printf("%s: admitted drag instructions, panel exclusion, native minimum, negative display origin and exact page restoration\n", ok ? "PASS" : "FAIL");
	return !ok;
}
