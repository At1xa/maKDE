// Per-desktop windows (src/menubar/space-windows.hpp), using only this test's own
// hidden windows: no desktop switches, no activation, no other app is touched.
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
    @autoreleasepool {
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
        [NSApp finishLaunching];
        spacesForWindows = (SpacesForWindows)dlsym(RTLD_DEFAULT, "SLSCopySpacesForWindows");
        mainConnection = (MainConnection)dlsym(RTLD_DEFAULT, "SLSMainConnectionID");
        if (!nativePresentation::matchingSkyLight((void *)spacesForWindows)) {
            puts("SKIP: SkyLight is not the reverse-engineered build");
            return 2;
        }
        auto targets = menuSpaces::targets();
        if (targets.empty()) return 2;

        std::set<std::string> keys;
        for (const auto &target : targets) keys.insert(target.key());
        check::equal(keys.size(), targets.size(), "every desktop has a distinct identity");

        NSPanel *source = hiddenPanel();
        NSUInteger windows = NSApp.windows.count;
        binding(source, targets);
        check::equal(NSApp.windows.count, windows, "Space rebinding creates no capture windows");
        [source close];
        return check::finish("Per-desktop windows");
    }
}
