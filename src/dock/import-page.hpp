#pragma once
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <sys/mman.h>
#include <cstring>

namespace importPage {
// Dock's __DATA_CONST rejects vm_protect, including VM_PROT_COPY. Prepare an
// anonymous read-only replacement before remapping it at the same address;
// authenticated neighboring slots keep their address discriminators intact.
inline kern_return_t write(void **slot, void *value) {
    auto address = reinterpret_cast<mach_vm_address_t>(slot);
    auto page = address & ~(mach_vm_address_t(vm_page_size) - 1);
    void *copy = mmap(nullptr, vm_page_size, PROT_READ | PROT_WRITE,
                      MAP_PRIVATE | MAP_ANON, -1, 0);
    if (copy == MAP_FAILED) return KERN_RESOURCE_SHORTAGE;
    std::memcpy(copy, reinterpret_cast<void *>(page), vm_page_size);
    std::memcpy(static_cast<char *>(copy) + address - page, &value, sizeof(value));
    kern_return_t result = KERN_PROTECTION_FAILURE;
    if (mprotect(copy, vm_page_size, PROT_READ) == 0) {
        vm_prot_t current = 0, maximum = 0;
        result = mach_vm_remap(mach_task_self(), &page, vm_page_size, 0,
                               VM_FLAGS_FIXED | VM_FLAGS_OVERWRITE,
                               mach_task_self(), reinterpret_cast<mach_vm_address_t>(copy),
                               false, &current, &maximum, VM_INHERIT_NONE);
    }
    munmap(copy, vm_page_size);
    return result;
}
}
