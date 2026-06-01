// Bounded, own-process Space-transition diagnostic; no injection or preferences.
// Build: clang++ -std=c++17 -Wall -Wextra -Werror -fobjc-arc research/tools/space-strips.mm -framework AppKit -o build/space-strips
// Run on an ordinary desktop: build/space-strips 60
// Watch orange/green versus blue while entering/leaving an existing fullscreen Space.
#import <AppKit/AppKit.h>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "../../src/menubar/native-presentation.hpp"

static NSPanel *strip(NSRect frame, NSColor *color, NSString *label,
                      NSWindowCollectionBehavior behavior) {
    NSPanel *panel = [[NSPanel alloc] initWithContentRect:frame
        styleMask:NSWindowStyleMaskBorderless | NSWindowStyleMaskNonactivatingPanel
        backing:NSBackingStoreBuffered defer:NO];
    panel.level = NSStatusWindowLevel + 1;
    panel.backgroundColor = color;
    panel.collectionBehavior = behavior;
    panel.ignoresMouseEvents = YES;
    panel.hidesOnDeactivate = NO;
    panel.releasedWhenClosed = NO;
    panel.title = label;
    NSTextField *text = [NSTextField labelWithString:label];
    text.frame = NSMakeRect(8, 12, frame.size.width - 16, 44);
    text.textColor = NSColor.whiteColor;
    text.font = [NSFont boldSystemFontOfSize:13];
    [panel.contentView addSubview:text];
    [panel orderFrontRegardless];
    printf("window=%ld behavior=0x%lx %s\n", (long)panel.windowNumber,
           (unsigned long)behavior, label.UTF8String);
    return panel;
}

int main(int argc, char **argv) {
    char *end = nullptr;
    errno = 0;
    bool perDesktop = argc == 3 && !strcmp(argv[2], "--per-desktop");
    double seconds = argc >= 2 ? strtod(argv[1], &end) : 0;
    if ((argc != 2 && !perDesktop) || end == argv[1] || *end || errno || !std::isfinite(seconds)
        || seconds <= 0 || seconds > 300) {
        fprintf(stderr, "usage: space-strips SECONDS [--per-desktop] (0 < SECONDS <= 300)\n");
        return 64;
    }
    @autoreleasepool {
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
        [NSApp finishLaunching];
        NSScreen *screen = NSScreen.mainScreen;
        if (!screen) return 1;
        NSRect bounds = screen.visibleFrame;
        CGFloat width = MIN(220., (bounds.size.width - 48.) / 3.);
        NSMutableArray<NSPanel *> *panels = [NSMutableArray array];
        NSArray<NSString *> *labels = @[@"ORANGE: this desktop", @"GREEN: desktop + stationary", @"BLUE: current panel flags"];
        NSArray<NSColor *> *colors = @[NSColor.systemOrangeColor, NSColor.systemGreenColor, NSColor.systemBlueColor];
        NSWindowCollectionBehavior flags[] = {NSWindowCollectionBehaviorDefault,
            NSWindowCollectionBehaviorStationary,
            NSWindowCollectionBehaviorCanJoinAllSpaces | NSWindowCollectionBehaviorFullScreenAuxiliary | NSWindowCollectionBehaviorStationary};
        for (NSUInteger i = perDesktop ? 2 : 0; i < 3; ++i)
            [panels addObject:strip(NSMakeRect(NSMinX(bounds) + 12 + i * (width + 12),
                NSMidY(bounds), width, 72), colors[i], labels[i], flags[i])];
        NSMutableSet<NSNumber *> *visited = [NSMutableSet set];
        // Create on arrival using AppKit's normal Space assignment. No private
        // membership mutation, desktop creation, or fullscreen switching.
        void (^populate)(void) = ^{
            if (!perDesktop) return;
            NSNumber *display = screen.deviceDescription[@"NSScreenNumber"];
            NSDictionary *current = nativePresentation::displaySpace(
                nativePresentation::managedDisplays(), display.unsignedIntValue);
            NSNumber *identity = current[@"id64"];
            NSNumber *type = current[@"type"];
            if (!identity || !type || type.intValue != 0 || [visited containsObject:identity]) return;
            [visited addObject:identity];
            printf("populate desktop=%llu\n", identity.unsignedLongLongValue);
            for (NSUInteger i = 0; i < 2; ++i)
                [panels addObject:strip(NSMakeRect(NSMinX(bounds) + 12 + i * (width + 12),
                    NSMidY(bounds), width, 72), colors[i],
                    [NSString stringWithFormat:@"%@ (%@)", labels[i], identity],
                    i == 0 ? NSWindowCollectionBehaviorDefault : NSWindowCollectionBehaviorStationary)];
        };
        populate();
        id observer = [NSWorkspace.sharedWorkspace.notificationCenter
            addObserverForName:NSWorkspaceActiveSpaceDidChangeNotification object:nil
            queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *) {
                populate();
                printf("Space changed");
                for (NSPanel *panel in panels)
                    printf(" %ld:visible=%d,onActiveSpace=%d", (long)panel.windowNumber,
                           panel.visible, panel.onActiveSpace);
                printf("\n"); fflush(stdout);
            }];
        fflush(stdout);
        @try {
            NSDate *until = [NSDate dateWithTimeIntervalSinceNow:seconds];
            while (until.timeIntervalSinceNow > 0) {
                NSEvent *event = [NSApp nextEventMatchingMask:NSEventMaskAny
                    untilDate:until inMode:NSDefaultRunLoopMode dequeue:YES];
                if (event) [NSApp sendEvent:event];
                [NSApp updateWindows];
            }
        } @finally {
            [NSWorkspace.sharedWorkspace.notificationCenter removeObserver:observer];
            for (NSPanel *panel in panels) [panel close];
        }
    }
    return 0;
}
