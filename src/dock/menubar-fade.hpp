// The KDE panel fades with Apple's menu bar in Mission Control, driven by the Dock itself.
//
// REA (Dock 14.5, SkyLight 995bcbdd): Mission Control fades the bar through the Dock's
// imports SLSTransactionSetMenuBarSystemOverrideAlpha(transaction, space, alpha) and
// SLSTransactionClearMenuBarSystemOverrideAlphas(transaction) (Dock call sites e.g.
// 0x10010e8bc..0x10010e948: clear, then set with the value read from its animation state).
// WindowServer applies that alpha only to its Menubar outputs and registered status items
// (_CGXSetMenuBarSystemOverrideAlpha -> update_menu_bar_alpha_on_space ->
// CGXWindow::set_window_list_system_alpha). The same per-window system alpha is
// SLSTransactionSetWindowSystemAlpha(transaction, window, alpha), which the Dock also imports.
// So the Dock's own calls are wrapped: in the same transaction and with the same value, the
// panel's windows get that system alpha. Nothing is timed or animated separately.
//
// The wrapper replaces the Dock's __DATA_CONST,__auth_got slots for the two imports. arm64e
// auth stubs load the slot into x16 and `braa x16, x17` with x17 = the slot's address, so a
// slot holds an IA-signed pointer discriminated by its own address.
#pragma once
#include <CoreGraphics/CoreGraphics.h>
#include <CoreFoundation/CoreFoundation.h>
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <mach-o/getsect.h>
#include <mach/mach.h>
#include <ptrauth.h>
#include <cstring>
#include <vector>
#include <string>
#include "import-page.hpp"

namespace menubarFade {
using SetOverride = void (*)(void *transaction, uint64_t space, float alpha);
using ClearOverrides = void (*)(void *transaction);
using SetSystemAlpha = void (*)(void *transaction, uint32_t window, float alpha);
using SpacesForWindows = CFArrayRef (*)(uint32_t connection, uint32_t mask, CFArrayRef windows);
using MainConnection = uint32_t (*)();

struct Slot { void **address = nullptr; void *saved = nullptr; };
struct Window { uint32_t id; uint64_t space; };
inline Slot setSlot, clearSlot;
inline SetOverride originalSet = nullptr;
inline ClearOverrides originalClear = nullptr;
inline SetSystemAlpha setSystemAlpha = nullptr;
inline std::vector<Window> windows; // the panel's windows for the fade in progress
inline bool collected = false;
inline unsigned long fades = 0;
inline std::string installError;

// mak4's panel surfaces sit at status level +1..+3 (panel-background.hpp backgroundLevel,
// menuLevel, statusLevel); Apple's own bar parts are already faded by WindowServer.
inline void collect() {
    windows.clear();
    collected = true;
    static auto spacesFor = (SpacesForWindows)dlsym(RTLD_DEFAULT, "SLSCopySpacesForWindows");
    static auto connection = (MainConnection)dlsym(RTLD_DEFAULT, "SLSMainConnectionID");
    CFArrayRef list = CGWindowListCopyWindowInfo(kCGWindowListOptionAll, kCGNullWindowID);
    if (!list) return;
    for (CFIndex i = 0; i < CFArrayGetCount(list); i++) {
        auto info = (CFDictionaryRef)CFArrayGetValueAtIndex(list, i);
        int layer = 0; uint32_t id = 0;
        CFNumberGetValue((CFNumberRef)CFDictionaryGetValue(info, kCGWindowLayer), kCFNumberIntType, &layer);
        CFNumberGetValue((CFNumberRef)CFDictionaryGetValue(info, kCGWindowNumber), kCFNumberSInt32Type, &id);
        if (layer < kCGStatusWindowLevel + 1 || layer > kCGStatusWindowLevel + 3) continue;
        uint64_t space = 0;
        if (spacesFor && connection) {
            CFNumberRef number = CFNumberCreate(nullptr, kCFNumberSInt32Type, &id);
            CFArrayRef ids = CFArrayCreate(nullptr, (const void **)&number, 1, &kCFTypeArrayCallBacks);
            if (CFArrayRef spaces = spacesFor(connection(), 7, ids)) {
                if (CFArrayGetCount(spaces) == 1) CFNumberGetValue((CFNumberRef)CFArrayGetValueAtIndex(spaces, 0), kCFNumberSInt64Type, &space);
                CFRelease(spaces);
            }
            CFRelease(ids); CFRelease(number);
        }
        windows.push_back({id, space});
    }
    CFRelease(list);
}
inline void wrappedSet(void *transaction, uint64_t space, float alpha) {
    originalSet(transaction, space, alpha);
    if (!collected) collect();
    ++fades;
    // Space 0 is every Space; otherwise only that Space's windows (a window on every Space has 0).
    for (auto &window : windows)
        if (!space || !window.space || window.space == space) setSystemAlpha(transaction, window.id, alpha);
}
inline void wrappedClear(void *transaction) {
    originalClear(transaction);
    for (auto &window : windows) setSystemAlpha(transaction, window.id, 1);
    windows.clear();
    collected = false;
}

// The main executable's __auth_got slot that currently points at `target`.
inline void **findSlot(void *target) {
    auto header = (const mach_header_64 *)_dyld_get_image_header(0);
    unsigned long size = 0;
    auto section = (void **)getsectiondata(header, "__DATA_CONST", "__auth_got", &size);
    if (!section) return nullptr;
    void *wanted = ptrauth_strip(target, ptrauth_key_asia);
    for (unsigned long i = 0; i < size / sizeof(void *); i++)
        if (ptrauth_strip(section[i], ptrauth_key_asia) == wanted) return &section[i];
    return nullptr;
}
inline bool write(void **slot, void *value) {
    auto result = importPage::write(slot, value);
    if (result != KERN_SUCCESS) {
        installError = "Cannot write Dock import page: " + std::to_string(result);
        return false;
    }
    return true;
}
inline bool replace(Slot &slot, void *target, void *replacement) {
    slot.address = findSlot(target);
    if (!slot.address) { installError = "Cannot find Dock import slot"; return false; }
    slot.saved = *slot.address;
    void *signedValue = ptrauth_sign_unauthenticated(ptrauth_strip(replacement, ptrauth_key_asia), ptrauth_key_asia, slot.address);
    if (!write(slot.address, signedValue)) { slot = {}; return false; }
    return true;
}

inline bool active() { return setSlot.address && clearSlot.address; }
// Starts following the Dock's menu-bar fade. False when the Dock does not import both calls.
inline bool install() {
    if (active()) return true;
    installError.clear();
    void *set = dlsym(RTLD_DEFAULT, "SLSTransactionSetMenuBarSystemOverrideAlpha");
    void *clear = dlsym(RTLD_DEFAULT, "SLSTransactionClearMenuBarSystemOverrideAlphas");
    setSystemAlpha = (SetSystemAlpha)dlsym(RTLD_DEFAULT, "SLSTransactionSetWindowSystemAlpha");
    if (!set || !clear || !setSystemAlpha) { installError = "Missing SkyLight menu-bar fade symbols"; return false; }
    originalSet = (SetOverride)set;
    originalClear = (ClearOverrides)clear;
    if (!replace(setSlot, set, (void *)wrappedSet)) return false;
    if (!replace(clearSlot, clear, (void *)wrappedClear)) { write(setSlot.address, setSlot.saved); setSlot = {}; return false; }
    return true;
}
inline void restore() {
    if (setSlot.address) write(setSlot.address, setSlot.saved);
    if (clearSlot.address) write(clearSlot.address, clearSlot.saved);
    setSlot = {}; clearSlot = {};
    windows.clear(); collected = false;
}
}
