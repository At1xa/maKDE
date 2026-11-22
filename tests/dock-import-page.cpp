#include "check.hpp"
#include "../src/dock/import-page.h"
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <mach-o/getsect.h>
#include <mach/mach_vm.h>
#include <ptrauth.h>
#include <sys/mman.h>
#include <unistd.h>
#include <vector>

__attribute__((noinline)) static pid_t call_getppid() { return getppid(); }

static pid_t fake_getppid() { return -4242; }

static void **find_got_slot(void *target) {
    const auto *header =
        reinterpret_cast<const mach_header_64 *>(_dyld_get_image_header(0));
    unsigned long size = 0;
    auto *section = reinterpret_cast<void **>(
        getsectiondata(header, "__DATA_CONST", "__auth_got", &size));
    if (!section) return nullptr;
    void *wanted = ptrauth_strip(target, ptrauth_key_asia);
    for (unsigned long i = 0; i < size / sizeof(void *); ++i) {
        if (ptrauth_strip(section[i], ptrauth_key_asia) == wanted)
            return &section[i];
    }
    return nullptr;
}

static size_t find_stub_offset(const uint32_t *stubs, unsigned long stub_size,
                               void **slot) {
    for (size_t i = 0; i + 4 <= stub_size / sizeof(uint32_t); i += 4) {
        const uint32_t *stub = stubs + i;
        if ((stub[0] & 0x9f00001fU) != 0x90000011U ||
            (stub[1] & 0xffc003ffU) != 0x91000231U ||
            stub[2] != 0xf9400230U || stub[3] != 0xd71f0a11U)
            continue;
        uint64_t imm = (((uint64_t)(stub[0] >> 5) & 0x7ffffU) << 2) |
                       ((stub[0] >> 29) & 0x3U);
        if (imm & (1ULL << 20)) imm |= ~0x1fffffULL;
        uintptr_t page =
            ((uintptr_t)stub & ~(uintptr_t)0xfff) + (uintptr_t)(imm << 12);
        uintptr_t target = page + ((stub[1] >> 10) & 0xfffU);
        if (target == reinterpret_cast<uintptr_t>(slot))
            return i * sizeof(uint32_t);
    }
    return SIZE_MAX;
}

int main() {
    void *target = dlsym(RTLD_DEFAULT, "getppid");
    void **slot = target ? find_got_slot(target) : nullptr;
    check::that(slot != nullptr, "locate real __DATA_CONST,__auth_got slot");
    if (!slot) return check::finish("Dock import page");

    const auto *header =
        reinterpret_cast<const mach_header_64 *>(_dyld_get_image_header(0));
    unsigned long stub_size = 0, got_size = 0;
    auto *stubs = reinterpret_cast<const uint8_t *>(
        getsectiondata(header, "__TEXT", "__auth_stubs", &stub_size));
    auto *got = reinterpret_cast<const uint8_t *>(
        getsectiondata(header, "__DATA_CONST", "__auth_got", &got_size));
    check::that(stubs && got && stub_size >= 16 && got_size >= sizeof(void *),
                "binary has __TEXT,__auth_stubs and __DATA_CONST,__auth_got");
    size_t stub_offset = find_stub_offset(
        reinterpret_cast<const uint32_t *>(stubs), stub_size, slot);
    check::that(stub_offset != SIZE_MAX,
                "locate matching __TEXT,__auth_stubs trampoline");

    std::vector<uint8_t> saved_stubs(stubs, stubs + stub_size);
    std::vector<uint8_t> saved_got(got, got + got_size);
    void *saved_slot = *slot;
    pid_t real_ppid = call_getppid();

    void *signed_replacement = ptrauth_sign_unauthenticated(
        ptrauth_strip(reinterpret_cast<void *>(fake_getppid), ptrauth_key_asia),
        ptrauth_key_asia, slot);
    check::equal(import_page_write(slot, signed_replacement), KERN_SUCCESS,
                 "redirect real import via its __TEXT,__auth_stubs trampoline");
    check::equal(call_getppid(), (pid_t)-4242,
                 "redirected call reaches replacement through auth stub");
    check::that(std::memcmp(got, saved_got.data(), got_size) == 0,
                "__DATA_CONST,__auth_got remains unmodified");
    check::that(
        std::memcmp(stubs, saved_stubs.data(), stub_offset) == 0 &&
            std::memcmp(stubs + stub_offset + 16,
                        saved_stubs.data() + stub_offset + 16,
                        stub_size - stub_offset - 16) == 0,
        "all neighboring auth stubs remain byte-identical");

    mach_vm_address_t region = reinterpret_cast<mach_vm_address_t>(slot);
    mach_vm_size_t size = 0;
    vm_region_basic_info_data_64_t info = {};
    mach_msg_type_number_t count = VM_REGION_BASIC_INFO_COUNT_64;
    mach_port_t object = MACH_PORT_NULL;
    auto result = mach_vm_region(
        mach_task_self(), &region, &size, VM_REGION_BASIC_INFO_64,
        reinterpret_cast<vm_region_info_t>(&info), &count, &object);
    check::equal(result, KERN_SUCCESS, "query the __auth_got mapping");
    check::equal(info.protection, VM_PROT_READ,
                 "__auth_got mapping stays read-only");
    if (object != MACH_PORT_NULL) mach_port_deallocate(mach_task_self(), object);

    region = reinterpret_cast<mach_vm_address_t>(stubs + stub_offset);
    size = 0;
    count = VM_REGION_BASIC_INFO_COUNT_64;
    object = MACH_PORT_NULL;
    result = mach_vm_region(
        mach_task_self(), &region, &size, VM_REGION_BASIC_INFO_64,
        reinterpret_cast<vm_region_info_t>(&info), &count, &object);
    check::equal(result, KERN_SUCCESS, "query the __auth_stubs mapping");
    check::equal(info.protection, VM_PROT_READ | VM_PROT_EXECUTE,
                 "__auth_stubs mapping stays read-execute");
    if (object != MACH_PORT_NULL) mach_port_deallocate(mach_task_self(), object);

    check::equal(import_page_write(slot, saved_slot), KERN_SUCCESS,
                 "restore the original auth stub");
    check::equal(call_getppid(), real_ppid,
                 "restored import calls original target again");
    check::that(std::memcmp(stubs, saved_stubs.data(), stub_size) == 0,
                "restoration preserves the entire __TEXT,__auth_stubs section");

    void *anon = mmap(nullptr, vm_page_size, PROT_READ | PROT_WRITE,
                      MAP_PRIVATE | MAP_ANON, -1, 0);
    if (anon != MAP_FAILED) {
        auto *anon_slot = static_cast<void **>(anon);
        int a = 1, b = 2;
        *anon_slot = &a;
        mprotect(anon, vm_page_size, PROT_READ);
        check::equal(import_page_write(anon_slot, &b), KERN_INVALID_ADDRESS,
                     "reject unbacked slot without an auth stub");
        munmap(anon, vm_page_size);
    }
    return check::finish("Dock import page");
}
