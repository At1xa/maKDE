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

NSArray<NSWindow *> *copyWindows() {
    NSMutableArray *found = [NSMutableArray new];
    for (NSWindow *window in NSApp.windows)
        if ([window.identifier isEqual:@"mak4.status-space-copy"]) [found addObject:window];
    return found;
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

void copies(NSPanel *source, const std::vector<menuSpaces::Target> &targets, bool clickable) {
    check::section(clickable ? "Tray copies that take clicks (Apple's replicant model)" : "Picture-only copies");
    const auto &active = targets.front();
    menuSpaces::DesktopCopies copies;
    if (clickable) copies.viewClass = NSImageView.class;
    copies.prepare(source, active);
    copies.present(source, targets, active, NSMakeRect(0, 0, 6, 6), false);

    size_t expected = 0;
    for (const auto &target : targets)
        if (!target.fullscreen && target.display == active.display) expected++;
    NSArray<NSWindow *> *made = copyWindows();
    check::equal(made.count, expected, "one copy per normal desktop on the display");

    bool onOwnDesktop = true, hidden = true, mouse = true, owned = true;
    for (NSWindow *window : made) {
        NSArray *spaces = spacesOf(window);
        if (spaces.count != 1 || [spaces.firstObject unsignedLongLongValue] != menuSpaces::target(window).parent) onOwnDesktop = false;
        if (window.visible || window.isAccessibilityElement) hidden = false;
        if (window.ignoresMouseEvents == clickable) mouse = false;
        if (!copies.owns(window)) owned = false;
    }
    check::that(onOwnDesktop, "each copy is on its own desktop");
    check::that(hidden, "copies stay hidden and out of accessibility while not presented");
    check::that(mouse, clickable ? "copies receive presses (a press must reach the real item)"
                                 : "picture-only copies let presses through");
    check::that(owned, "the copies know they are theirs (a press finds its item)");
    check::that(!copies.owns(source), "the real item's window is not mistaken for a copy");

    NSMutableArray<NSNumber *> *numbers = [NSMutableArray new];
    for (NSWindow *window : made) [numbers addObject:@(window.windowNumber)];
    copies.clear();
    check::equal(copyWindows().count, 0ul, "clearing closes every copy");
    bool serverForgot = true;
    for (NSNumber *number in numbers) {
        NSArray *left = CFBridgingRelease(CGWindowListCopyWindowInfo(kCGWindowListOptionIncludingWindow, number.unsignedIntValue));
        for (NSDictionary *info in left)
            if ([info[(id)kCGWindowNumber] isEqual:number]) serverForgot = false;
    }
    check::that(serverForgot, "WindowServer no longer has the closed copies");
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
        binding(source, targets);
        copies(source, targets, false);
        copies(source, targets, true);
        [source close];
        return check::finish("Per-desktop windows");
    }
}
