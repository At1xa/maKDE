#include "check.hpp"
#include "../src/dock/import-page.hpp"
#include <mach/mach_vm.h>
#include <sys/mman.h>
#include <vector>

int main() {
    void *page = mmap(nullptr, vm_page_size, PROT_READ | PROT_WRITE,
                      MAP_PRIVATE | MAP_ANON, -1, 0);
    if (page == MAP_FAILED) return 1;
    auto slots = static_cast<void **>(page);
    int original = 1, replacement = 2;
    for (size_t i = 0; i < vm_page_size / sizeof(void *); ++i) slots[i] = &original;
    std::vector<char> saved(vm_page_size);
    std::memcpy(saved.data(), page, vm_page_size);
    if (mprotect(page, vm_page_size, PROT_READ)) return 1;
    auto slot = slots + vm_page_size / sizeof(void *) - 1;
    check::equal(importPage::write(slot, &replacement), KERN_SUCCESS,
                 "replace a slot at the end of a read-only page");
    check::that(*slot == &replacement, "replacement is visible at the original address");
    check::that(std::memcmp(page, saved.data(), vm_page_size - sizeof(void *)) == 0,
                "all neighboring slots remain byte-identical");
    mach_vm_address_t region = reinterpret_cast<mach_vm_address_t>(page);
    mach_vm_size_t size = 0;
    vm_region_basic_info_data_64_t info = {};
    mach_msg_type_number_t count = VM_REGION_BASIC_INFO_COUNT_64;
    mach_port_t object = MACH_PORT_NULL;
    auto result = mach_vm_region(mach_task_self(), &region, &size, VM_REGION_BASIC_INFO_64,
                                 reinterpret_cast<vm_region_info_t>(&info), &count, &object);
    check::equal(result, KERN_SUCCESS, "query the replacement mapping");
    check::equal(info.protection, VM_PROT_READ, "replacement mapping stays read-only");
    if (object != MACH_PORT_NULL) mach_port_deallocate(mach_task_self(), object);
    check::equal(importPage::write(slot, &original), KERN_SUCCESS, "restore the original slot");
    check::that(std::memcmp(page, saved.data(), vm_page_size) == 0,
                "restoration preserves the entire original page");
    munmap(page, vm_page_size);
    return check::finish("Dock import page");
}
