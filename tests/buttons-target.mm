#import <AppKit/AppKit.h>
#include <cstdio>
#include <cstdlib>
#include <chrono>
#include <objc/message.h>
#include <dlfcn.h>
#include <signal.h>
#import <QuartzCore/QuartzCore.h>
int main() {
  @autoreleasepool {
    [NSApplication sharedApplication];
    [NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
    NSWindow *window = [[NSWindow alloc] initWithContentRect:NSMakeRect(100, 100, 300, 200)
       styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable
       backing:NSBackingStoreBuffered defer:NO];
    window.title = @"mak4 disposable button test";
    [window orderBack:nil];
    signal(SIGUSR1, SIG_IGN);
    dispatch_source_t signalSource = dispatch_source_create(DISPATCH_SOURCE_TYPE_SIGNAL, SIGUSR1, 0, dispatch_get_main_queue());
    dispatch_source_set_event_handler(signalSource, ^{
      auto begin = std::chrono::steady_clock::now();
      unsigned widths[3] = {};
      bool supported = true;
      SEL selector = sel_registerName("updateLayerWithFrame:inView:");
      for (unsigned b = 0; b < 3; ++b) {
        NSButton *button = [window standardWindowButton:(NSWindowButton)b];
        id cell = button.cell;
        if (![cell respondsToSelector:selector]) { supported = false; continue; }
        auto update = (void (*)(id, SEL, CGRect, id))[cell methodForSelector:selector];
        for (unsigned i = 0; i < 3000; ++i) update(cell, selector, button.bounds, button);
        id contents = button.layer.contents;
        if (contents && CFGetTypeID((__bridge CFTypeRef)contents) == CGImageGetTypeID()) widths[b] = (unsigned)CGImageGetWidth((__bridge CGImageRef)contents);
      }
      auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count();
      printf("{\"draw_9000_ms\":%.3f,\"supported\":%s,\"widths\":[%u,%u,%u]}\n", ms, supported ? "true" : "false", widths[0], widths[1], widths[2]); fflush(stdout);
    });
    dispatch_resume(signalSource);
    // Leave the AppKit main loop running so native commands can dispatch to it.
    dispatch_async(dispatch_get_main_queue(), ^{ puts("ready"); fflush(stdout); });
    [NSApp run];
  }
}
