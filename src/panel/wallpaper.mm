// mak4 wallpaper host. Apple's Dock owns the on-screen wallpaper windows (named
// "Wallpaper-<UUID>", owner "Dock") and they die when the Dock stops. This shows the
// desktop picture in mak4's own window per display so the desktop keeps its picture
// without Apple's Dock.
//
// It runs only in place of Apple's Dock, never beside it: whatever stops the Dock
// starts this host. The windows use the Dock's own wallpaper level (one below
// kCGDesktopWindowLevel, -2147483624), under the desktop icons.
// Pictures are layer contents (GPU composited, never redrawn by the CPU), decoded once
// per file off the main thread at the pixel size the display needs. Changes come from
// Space switches, display changes and WallpaperAgent's store file; each only re-queries
// NSWorkspace and touches a window when its picture or options actually changed.
//
// usage: mak4-wallpaper [SECONDS]   (0 or absent: run until SIGINT/SIGTERM/SIGHUP)
#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#import <ImageIO/ImageIO.h>
#include <fcntl.h>
#include <unistd.h>
#include <csignal>
#include <cmath>
#include <initializer_list>

namespace {
NSString *const storeDirectory = [NSHomeDirectory() stringByAppendingPathComponent:@"Library/Application Support/com.apple.wallpaper/Store"];

// What NSWorkspace reports for one display; equal states need no work.
struct State {
 NSURL *url = nil; NSColor *fill = nil; NSImageScaling scaling = NSImageScaleProportionallyUpOrDown; BOOL clip = NO;
 NSSize points{}; CGFloat backing = 1;
 bool operator==(const State &o) const {
  return [url isEqual:o.url] && [fill isEqual:o.fill] && scaling == o.scaling && clip == o.clip
      && NSEqualSizes(points, o.points) && backing == o.backing;
 }
};
State stateFor(NSScreen *screen) {
 NSWorkspace *workspace = NSWorkspace.sharedWorkspace;
 NSDictionary *options = [workspace desktopImageOptionsForScreen:screen];
 State s;
 s.url = [workspace desktopImageURLForScreen:screen];
 s.fill = options[NSWorkspaceDesktopImageFillColorKey] ?: NSColor.blackColor;
 s.scaling = (NSImageScaling)[options[NSWorkspaceDesktopImageScalingKey] integerValue];
 s.clip = [options[NSWorkspaceDesktopImageAllowClippingKey] boolValue];
 s.points = screen.frame.size; s.backing = screen.backingScaleFactor;
 return s;
}
// The scale that maps image pixels to display points (the same rules as the earlier
// drawRect implementation, from NSWorkspace's scaling/clipping options).
double scaleFor(const State &s, double width, double height) {
 double sx = s.points.width / width, sy = s.points.height / height;
 switch (s.scaling) {
  case NSImageScaleNone: return 1;
  case NSImageScaleProportionallyDown: return std::fmin(s.clip ? std::fmax(sx, sy) : std::fmin(sx, sy), 1);
  case NSImageScaleAxesIndependently: return std::fmax(sx, sy); // stretched; decode for the larger axis
  default: return s.clip ? std::fmax(sx, sy) : std::fmin(sx, sy);
 }
}
// Decodes url for s at no more pixels than the display shows (a 6K picture on a 1440x900
// panel would otherwise hold ~100 MB). Returns +1 or null. Safe off the main thread.
CGImageRef decode(const State &s) {
 if (!s.url) return nullptr;
 CGImageSourceRef source = CGImageSourceCreateWithURL((__bridge CFURLRef)s.url, nullptr);
 if (!source) return nullptr;
 NSDictionary *properties = CFBridgingRelease(CGImageSourceCopyPropertiesAtIndex(source, 0, nullptr));
 double width = [properties[(id)kCGImagePropertyPixelWidth] doubleValue], height = [properties[(id)kCGImagePropertyPixelHeight] doubleValue];
 CGImageRef image = nullptr;
 if (width > 0 && height > 0) {
  double longest = std::fmax(width, height) * scaleFor(s, width, height) * s.backing;
  NSDictionary *thumbnail = @{(id)kCGImageSourceCreateThumbnailFromImageAlways: @YES,
                              (id)kCGImageSourceCreateThumbnailWithTransform: @YES,
                              (id)kCGImageSourceShouldCacheImmediately: @YES,
                              (id)kCGImageSourceThumbnailMaxPixelSize: @(std::ceil(longest))};
  NSDictionary *full = @{(id)kCGImageSourceShouldCacheImmediately: @YES};
  image = longest < std::fmax(width, height)
        ? CGImageSourceCreateThumbnailAtIndex(source, 0, (__bridge CFDictionaryRef)thumbnail)
        : CGImageSourceCreateImageAtIndex(source, 0, (__bridge CFDictionaryRef)full);
 }
 CFRelease(source);
 return image;
}
NSString *gravityFor(const State &s, CGImageRef image) {
 switch (s.scaling) {
  case NSImageScaleAxesIndependently: return kCAGravityResize;
  case NSImageScaleNone: return kCAGravityCenter;
  case NSImageScaleProportionallyDown: {
   // Only shrinks: a picture that already fits is centred at its own size.
   double w = CGImageGetWidth(image) / s.backing, h = CGImageGetHeight(image) / s.backing;
   if (w <= s.points.width && h <= s.points.height) return kCAGravityCenter;
   return s.clip ? kCAGravityResizeAspectFill : kCAGravityResizeAspect;
  }
  default: return s.clip ? kCAGravityResizeAspectFill : kCAGravityResizeAspect;
 }
}
}

@interface MAK4WallpaperWindow : NSWindow
@property(nonatomic) CGDirectDisplayID display;
@property(nonatomic) NSUInteger generation; // the latest requested picture
@end
@implementation MAK4WallpaperWindow {
 State _shown;
 bool _hasState;
}
- (BOOL)canBecomeKeyWindow { return NO; }
- (BOOL)canBecomeMainWindow { return NO; }
- (void)apply:(NSScreen *)screen queue:(dispatch_queue_t)queue {
 if (!NSEqualRects(self.frame, screen.frame)) [self setFrame:screen.frame display:NO];
 State next = stateFor(screen);
 if (_hasState && next == _shown) return;
 _shown = next; _hasState = true;
 NSUInteger generation = ++self.generation;
 CALayer *layer = self.contentView.layer;
 [CATransaction begin]; [CATransaction setDisableActions:YES];
 layer.backgroundColor = [next.fill colorUsingColorSpace:NSColorSpace.sRGBColorSpace].CGColor ?: NSColor.blackColor.CGColor;
 [CATransaction commit];
 __weak MAK4WallpaperWindow *weak = self;
 dispatch_async(queue, ^{
  CGImageRef image = decode(next);
  dispatch_async(dispatch_get_main_queue(), ^{
   MAK4WallpaperWindow *window = weak;
   // A newer picture was requested while this one decoded; drop the stale result.
   if (window && window.generation == generation) {
    [CATransaction begin]; [CATransaction setDisableActions:YES];
    CALayer *target = window.contentView.layer;
    target.contents = (__bridge id)image;
    target.contentsScale = next.scaling == NSImageScaleNone ? 1 : next.backing;
    target.contentsGravity = image ? gravityFor(next, image) : kCAGravityResize;
    [CATransaction commit];
    fprintf(stderr, "mak4-wallpaper: display %u shows %s (%zux%zu px, %s)\n", window.display,
            next.url.path.UTF8String ?: "(fill colour)", image ? CGImageGetWidth(image) : 0,
            image ? CGImageGetHeight(image) : 0, target.contentsGravity.UTF8String);
   }
   if (image) CGImageRelease(image);
  });
 });
}
@end

@interface MAK4WallpaperHost : NSObject
@end
@implementation MAK4WallpaperHost {
 NSMutableDictionary<NSNumber *, MAK4WallpaperWindow *> *_windows;
 NSMutableArray *_observers;
 dispatch_queue_t _decoder;
 dispatch_source_t _store;
 bool _pending;
}
- (instancetype)init {
 if ((self = [super init])) {
  _windows = [NSMutableDictionary new]; _observers = [NSMutableArray new];
  _decoder = dispatch_queue_create("org.mak4.wallpaper.decode", dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_UTILITY, 0));
 }
 return self;
}
- (MAK4WallpaperWindow *)windowFor:(NSScreen *)screen {
 MAK4WallpaperWindow *window = [[MAK4WallpaperWindow alloc] initWithContentRect:screen.frame styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO];
 window.releasedWhenClosed = NO; window.hidesOnDeactivate = NO; window.hasShadow = NO; window.opaque = YES;
 window.backgroundColor = NSColor.blackColor;
 // The Dock's own wallpaper level.
 window.level = CGWindowLevelForKey(kCGDesktopWindowLevelKey) - 1;
 window.ignoresMouseEvents = YES; window.animationBehavior = NSWindowAnimationBehaviorNone;
 window.collectionBehavior = NSWindowCollectionBehaviorCanJoinAllSpaces | NSWindowCollectionBehaviorStationary
                           | NSWindowCollectionBehaviorIgnoresCycle | NSWindowCollectionBehaviorFullScreenAuxiliary;
 NSView *view = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, NSWidth(screen.frame), NSHeight(screen.frame))];
 view.wantsLayer = YES; view.layerContentsRedrawPolicy = NSViewLayerContentsRedrawNever;
 view.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
 window.contentView = view;
 window.display = [screen.deviceDescription[@"NSScreenNumber"] unsignedIntValue];
 [window orderBack:nil];
 return window;
}
// Displays added or removed get or lose a window; existing ones keep theirs.
- (void)refresh {
 _pending = false;
 NSMutableSet *present = [NSMutableSet new];
 for (NSScreen *screen in NSScreen.screens) {
  NSNumber *key = screen.deviceDescription[@"NSScreenNumber"]; if (!key) continue;
  [present addObject:key];
  MAK4WallpaperWindow *window = _windows[key] ?: (_windows[key] = [self windowFor:screen]);
  [window apply:screen queue:_decoder];
 }
 for (NSNumber *key in _windows.allKeys)
  if (![present containsObject:key]) { [_windows[key] orderOut:nil]; [_windows[key] close]; [_windows removeObjectForKey:key]; }
}
// Bursts (a Space switch also rewrites WallpaperAgent's store) collapse into one refresh.
- (void)schedule {
 if (_pending) return;
 _pending = true;
 __weak MAK4WallpaperHost *weak = self;
 dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 100 * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{ [weak refresh]; });
}
- (void)watchStore {
 // WallpaperAgent replaces Index.plist when a picture is chosen; the directory's
 // write event covers the atomic rename. No polling.
 int fd = open(storeDirectory.fileSystemRepresentation, O_EVTONLY | O_CLOEXEC);
 if (fd < 0) return;
 _store = dispatch_source_create(DISPATCH_SOURCE_TYPE_VNODE, (uintptr_t)fd, DISPATCH_VNODE_WRITE | DISPATCH_VNODE_EXTEND, dispatch_get_main_queue());
 __weak MAK4WallpaperHost *weak = self;
 dispatch_source_set_event_handler(_store, ^{ [weak schedule]; });
 dispatch_source_set_cancel_handler(_store, ^{ close(fd); });
 dispatch_resume(_store);
}
- (void)start {
 [self refresh];
 __weak MAK4WallpaperHost *weak = self;
 [_observers addObject:[NSNotificationCenter.defaultCenter addObserverForName:NSApplicationDidChangeScreenParametersNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *) { [weak schedule]; }]];
 NSNotificationCenter *workspace = NSWorkspace.sharedWorkspace.notificationCenter;
 for (NSString *name in @[NSWorkspaceActiveSpaceDidChangeNotification, NSWorkspaceDidWakeNotification])
  [_observers addObject:[workspace addObserverForName:name object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *) { [weak schedule]; }]];
 [self watchStore];
 fprintf(stderr, "mak4-wallpaper: %lu display(s) at window level %ld\n", (unsigned long)_windows.count, (long)CGWindowLevelForKey(kCGDesktopWindowLevelKey) - 1);
}
- (void)stop {
 for (id observer in _observers) { [NSNotificationCenter.defaultCenter removeObserver:observer]; [NSWorkspace.sharedWorkspace.notificationCenter removeObserver:observer]; }
 [_observers removeAllObjects];
 if (_store) { dispatch_source_cancel(_store); _store = nil; }
 for (MAK4WallpaperWindow *window in _windows.allValues) { [window orderOut:nil]; [window close]; }
 [_windows removeAllObjects];
}
@end

int main(int argc, char **argv) {
 @autoreleasepool {
  double duration = argc >= 2 ? atof(argv[1]) : 0;
  [NSApplication sharedApplication];
  [NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
  MAK4WallpaperHost *host = [MAK4WallpaperHost new];
  [host start];
  void (^stop)(void) = ^{
   [NSApp stop:nil];
   // Wake an idle event wait so stop takes effect without an input event.
   [NSApp postEvent:[NSEvent otherEventWithType:NSEventTypeApplicationDefined location:NSZeroPoint modifierFlags:0 timestamp:0 windowNumber:0 context:nil subtype:0 data1:0 data2:0] atStart:NO];
  };
  // The sources must outlive this scope: a released source never fires.
  NSMutableArray *signals = [NSMutableArray new];
  for (int number : {SIGINT, SIGTERM, SIGHUP}) {
   signal(number, SIG_IGN);
   dispatch_source_t source = dispatch_source_create(DISPATCH_SOURCE_TYPE_SIGNAL, (uintptr_t)number, 0, dispatch_get_main_queue());
   dispatch_source_set_event_handler(source, stop); dispatch_resume(source);
   [signals addObject:source];
  }
  if (duration > 0) [NSRunLoop.mainRunLoop addTimer:[NSTimer timerWithTimeInterval:duration repeats:NO block:^(NSTimer *) { stop(); }] forMode:NSRunLoopCommonModes];
  [NSApp run];
  [host stop];
  for (dispatch_source_t source in signals) dispatch_source_cancel(source);
 }
 return 0;
}
