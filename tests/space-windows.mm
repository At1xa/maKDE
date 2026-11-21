// Per-desktop windows (src/menubar/space-windows.hpp), using only this test's own
// hidden windows: no desktop switches, no activation, no other app is touched.
#import <AppKit/AppKit.h>
#include <dlfcn.h>
#include <mach-o/loader.h>
#include "../src/menubar/skylight-build.h"
#include "../src/menubar/space-windows.hpp"
#include "check.hpp"
#include <set>

using SpacesForWindows = CFArrayRef (*)(uint32_t, uint32_t, CFArrayRef);
using MainConnection = uint32_t (*)();
SpacesForWindows spacesForWindows;
MainConnection mainConnection;

// The desktops (Space IDs) WindowServer has the window on.
NSArray<NSNumber *> *spacesOf(NSWindow *window) {
    NSArray *ids = @[@(window.windowNumber)];
    return CFBridgingRelease(spacesForWindows(mainConnection(), 7, (__bridge CFArrayRef)ids));
}

NSPanel *hiddenPanel() {
    NSPanel *panel = [[NSPanel alloc] initWithContentRect:NSMakeRect(0, 0, 6, 6)
                                                styleMask:NSWindowStyleMaskBorderless | NSWindowStyleMaskNonactivatingPanel
                                                  backing:NSBackingStoreBuffered defer:NO];
    panel.releasedWhenClosed = NO;
    return panel;
}

void binding(NSPanel *source, const std::vector<menuSpaces::Target> &targets) {
    check::section("Moving one window between desktops");
    NSView *root = source.contentView;
    NSInteger number = source.windowNumber;
    bool alwaysOnTarget = true, neverAllSpaces = true, sameWindow = true;
    for (int round = 0; round < 3; round++) {
        for (const auto &target : targets) {
            menuSpaces::bind(source, target);
            NSArray *spaces = spacesOf(source);
            if (spaces.count != 1 || [spaces.firstObject unsignedLongLongValue] != target.parent) {
                alwaysOnTarget = false;
                printf("        round %d: wanted desktop %llu, got %s\n", round, target.parent, spaces.description.UTF8String);
            }
            auto sticky = NSWindowCollectionBehaviorCanJoinAllSpaces | NSWindowCollectionBehaviorFullScreenAuxiliary;
            if (!(source.collectionBehavior & NSWindowCollectionBehaviorStationary)) neverAllSpaces = false; // stays put in Mission Control
            if (source.collectionBehavior & NSWindowCollectionBehaviorManaged) neverAllSpaces = false;
            if (source.collectionBehavior & sticky) neverAllSpaces = false;
            if (source.windowNumber != number || source.contentView != root || source.visible) sameWindow = false;
        }
    }
    check::that(alwaysOnTarget, "the window is on exactly its target desktop, every time");
    check::that(neverAllSpaces, "it never becomes an all-desktops window, and stays put in Mission Control");
    check::that(sameWindow, "it stays the same hidden window with the same content");
}

int main() {
    mak4_space_target a[2]{};
    a[0].display = a[1].display = 1;
    a[0].space = 2; a[1].space = 3;
    mak4_space_target b[] = {a[0], a[1]};
    check::that(mak4_space_targets_equal(nullptr,0,nullptr,0), "empty target lists match");
    check::that(!mak4_space_targets_equal(a,2,b,1), "a removed desktop changes topology");
    b[0].parent = 50; b[0].fullscreen = 1;
    check::that(mak4_space_targets_equal(a,2,b,2), "presentation changes preserve desktop identity");
    b[0].display++;
    check::that(!mak4_space_targets_equal(a,2,b,2), "display identity matters");
    b[0] = a[1]; b[1] = a[0];
    check::that(!mak4_space_targets_equal(a,2,b,2), "desktop order matters");
    @autoreleasepool {
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
        [NSApp finishLaunching];
        spacesForWindows = (SpacesForWindows)dlsym(RTLD_DEFAULT, "SLSCopySpacesForWindows");
        mainConnection = (MainConnection)dlsym(RTLD_DEFAULT, "SLSMainConnectionID");
        if (!mak4_skylight_build((void *)spacesForWindows)) {
            puts("SKIP: SkyLight is not the reverse-engineered build");
            return 2;
        }
        auto targets = menuSpaces::targets();
        if (targets.empty()) return 2;

        std::set<std::string> keys;
        for (const auto &target : targets) keys.insert(menuSpaces::key(target));
        check::equal(keys.size(), targets.size(), "every desktop has a distinct identity");

        NSPanel *source = hiddenPanel();
        NSUInteger windows = NSApp.windows.count;
        binding(source, targets);
        auto updated = targets.front();
        menuSpaces::bind(source, updated);
        updated.parent++;
        updated.fullscreen = !updated.fullscreen;
        menuSpaces::bind(source, updated);
        auto stored = menuSpaces::target(source);
        check::equal(stored.parent, updated.parent,
            "unchanged output refreshes its managed parent");
        check::that(stored.fullscreen == updated.fullscreen,
            "unchanged output refreshes fullscreen metadata");
        updated.display ^= 1;
        menuSpaces::bind(source, updated);
        NSArray *assigned = spacesOf(source);
        check::that(assigned.count == 1 &&
            [assigned.firstObject unsignedLongLongValue] == targets.front().parent,
            "display identity change preserves the same Space assignment");
        menuSpaces::bind(source, targets.front());
        stored = menuSpaces::target(source);
        check::equal(stored.parent, targets.front().parent,
            "restoring the binding restores its managed parent");
        mak4_space_target invalid{};
        check::that(!mak4_space_bind(source, &invalid),
            "missing target is rejected without rebinding");
        check::equal(menuSpaces::target(source).space, stored.space,
            "invalid target preserves the binding");
        check::equal(NSApp.windows.count, windows, "Space rebinding creates no capture windows");
        [source close];
        return check::finish("Per-desktop windows");
    }
}
