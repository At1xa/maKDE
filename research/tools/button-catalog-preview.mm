// button-catalog-preview DIR [SECONDS]: what the window buttons look like with the
// system appearance catalogs patched (src/buttons/catalog.mm), without touching the
// system. In this process only, CoreUI opens SystemAppearance.bundle catalogs from DIR
// when DIR has a copy, so AppKit draws, hovers and presses its own buttons from them.
#import <AppKit/AppKit.h>
#include <objc/runtime.h>

static NSString *directory;
static IMP realOpen, realOpenWriting;

static NSString *redirected(NSString *path) {
    if (![path containsString:@"SystemAppearance.bundle"]) return path;
    NSString *copy = [directory stringByAppendingPathComponent:path.lastPathComponent];
    return [NSFileManager.defaultManager fileExistsAtPath:copy] ? copy : path;
}
static id openPath(id self, SEL cmd, NSString *path) {
    return ((id (*)(id, SEL, NSString *))realOpen)(self, cmd, redirected(path));
}
static id openPathWriting(id self, SEL cmd, NSString *path, BOOL writing) {
    return ((id (*)(id, SEL, NSString *, BOOL))realOpenWriting)(self, cmd, redirected(path), writing);
}

static NSWindow *window(NSString *title, NSRect frame, NSString *appearance, BOOL transparent, BOOL edited) {
    NSWindow *w = [[NSWindow alloc] initWithContentRect:frame
        styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable
        backing:NSBackingStoreBuffered defer:NO];
    w.releasedWhenClosed = NO;
    w.title = title;
    if (appearance) w.appearance = [NSAppearance appearanceNamed:appearance];
    w.titlebarAppearsTransparent = transparent;
    w.documentEdited = edited;
    [w makeKeyAndOrderFront:nil];
    return w;
}

int main(int argc, char **argv) {
    @autoreleasepool {
        if (argc < 2 || argc > 3) {
            fprintf(stderr, "usage: button-catalog-preview DIR [SECONDS]\n");
            return 2;
        }
        directory = @(argv[1]);
        Class storage = NSClassFromString(@"CUICommonAssetStorage");
        realOpen = method_setImplementation(class_getInstanceMethod(storage, sel_registerName("initWithPath:")), (IMP)openPath);
        realOpenWriting = method_setImplementation(class_getInstanceMethod(storage, sel_registerName("initWithPath:forWriting:")), (IMP)openPathWriting);

        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
        NSRect screen = NSScreen.mainScreen.visibleFrame;
        CGFloat x = NSMinX(screen) + 40, y = NSMaxY(screen) - 160;
        NSArray *windows = @[
            window(@"Title bar", NSMakeRect(x, y, 300, 80), nil, NO, NO),
            window(@"Transparent title bar", NSMakeRect(x + 330, y, 300, 80), nil, YES, NO),
            window(@"Unsaved changes", NSMakeRect(x, y - 140, 300, 80), nil, NO, YES),
            window(@"Light appearance", NSMakeRect(x + 330, y - 140, 300, 80), NSAppearanceNameAqua, NO, NO),
        ];
        [NSApp activateIgnoringOtherApps:YES];
        [windows.firstObject makeKeyAndOrderFront:nil];
        double seconds = argc == 3 ? atof(argv[2]) : 60;
        printf("Preview for %.0f s: hover, press and click between the windows; Ctrl-C ends it.\n", seconds);
        fflush(stdout);
        [NSApp performSelector:@selector(terminate:) withObject:nil afterDelay:seconds];
        [NSApp run];
    }
    return 0;
}
