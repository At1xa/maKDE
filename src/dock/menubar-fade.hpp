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
#include <sstream>
#include "import-page.hpp"
#include "../inject/calls.h"

namespace { namespace menubarFade {
using SetOverride = void (*)(void *transaction, uint64_t space, float alpha);
using ClearOverrides = void (*)(void *transaction);
using SetSystemAlpha = void (*)(void *transaction, uint32_t window, float alpha);

struct Slot { void **address = nullptr; void *saved = nullptr; };
struct Window { uint32_t id; uint64_t space; };
inline Slot setSlot, clearSlot;
inline SetOverride originalSet = nullptr;
inline ClearOverrides originalClear = nullptr;
inline SetSystemAlpha setSystemAlpha = nullptr;
inline std::vector<Window> windows; // the panel's windows for the fade in progress
inline CFMessagePortRef registry = nullptr;
inline unsigned long fades = 0, clears = 0, applied = 0;
inline float lastAlpha = 1, minAlpha = 1; // what reached the panel windows since install
inline std::string installError;

// Only the panel host can identify its output windows. Window levels are shared
// by unrelated applications and must never be used as an ownership test.
inline void registerWindows(CFDataRef data) {
    windows.clear();
    if(!data)return;
    std::istringstream input(std::string((const char *)CFDataGetBytePtr(data),CFDataGetLength(data)));
    Window window;
    while(windows.size()<256 && input>>window.id>>window.space)
        if(window.id && window.space)windows.push_back(window);
}
inline CFDataRef receiveWindows(CFMessagePortRef,SInt32,CFDataRef data,void *) {
    registerWindows(data);return nullptr;
}
inline void releaseRegistry() {
    if(registry){CFMessagePortInvalidate(registry);CFRelease(registry);registry=nullptr;}
}
inline bool listen() {
    registry=CFMessagePortCreateLocal(nullptr,CFSTR("org.mak4.panel.fade"),receiveWindows,nullptr,nullptr);
    if(!registry){installError="Panel fade registry is already owned";return false;}
    CFRunLoopSourceRef source=CFMessagePortCreateRunLoopSource(nullptr,registry,0);
    CFRunLoopAddSource(CFRunLoopGetMain(),source,kCFRunLoopCommonModes);CFRelease(source);
    return true;
}
// Bootstrap only, before installing the animation wrappers. No IPC or run-loop
// pumping is allowed while the Dock has an animation transaction open.
inline void collect(CFStringRef hostName=CFSTR("org.mak4.panel.host")) {
    windows.clear();
    CFMessagePortRef host=CFMessagePortCreateRemote(nullptr,hostName);
    if(!host)return;
    CFDataRef response=nullptr;
    auto result=CFMessagePortSendRequest(host,3,nullptr,.01,.01,kCFRunLoopDefaultMode,&response);
    CFRelease(host);
    if(result==kCFMessagePortSuccess && response)registerWindows(response);
    if(response)CFRelease(response);
}
// The Dock reaches both wrappers through its import slots; each call is in the
// image's call group (calls.h), so an unload waits for it.
inline void wrappedSet(void *transaction, uint64_t space, float alpha) {
    dispatch_group_enter(mak4_calls());
    originalSet(transaction, space, alpha);
    ++fades;
    // Space 0 is every Space; otherwise only that Space's windows (a window on every Space has 0).
    for (auto &window : windows)
        if (!space || !window.space || window.space == space) {
            setSystemAlpha(transaction, window.id, alpha);
            ++applied; lastAlpha = alpha; if (alpha < minAlpha) minAlpha = alpha;
        }
    dispatch_group_leave(mak4_calls());
}
inline void wrappedClear(void *transaction) {
    dispatch_group_enter(mak4_calls());
    originalClear(transaction);
    ++clears;
    for (auto &window : windows) setSystemAlpha(transaction, window.id, 1);
    if (!windows.empty()) lastAlpha = 1;
    dispatch_group_leave(mak4_calls());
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
    if(!listen())return false;
    collect();
    if (!replace(setSlot, set, (void *)wrappedSet)) {releaseRegistry();return false;}
    if (!replace(clearSlot, clear, (void *)wrappedClear)) { write(setSlot.address, setSlot.saved); setSlot = {}; releaseRegistry();return false; }
    return true;
}
inline void restore() {
    if (setSlot.address) write(setSlot.address, setSlot.saved);
    if (clearSlot.address) write(clearSlot.address, clearSlot.saved);
    setSlot = {}; clearSlot = {};
    windows.clear();releaseRegistry();
    fades = clears = applied = 0; lastAlpha = minAlpha = 1;
}
} }
