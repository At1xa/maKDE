/*
 * mak4 wallpaper host. Apple's Dock owns the on-screen wallpaper windows
 * ("Wallpaper-<UUID>", owner "Dock") and they die when the Dock stops. This
 * shows the desktop picture in mak4's own window per display so the desktop
 * keeps its picture without Apple's Dock.
 *
 * usage: mak4-wallpaper [SECONDS]   (0 or absent: run until signal)
 */
#import <AppKit/AppKit.h>
#import <ImageIO/ImageIO.h>
#import <QuartzCore/QuartzCore.h>
#include <fcntl.h>
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

struct wallpaper_state {
	NSURL *url;
	NSColor *fill;
	NSImageScaling scaling;
	BOOL clip;
	NSSize points;
	CGFloat backing;
};

static int
states_equal(const struct wallpaper_state *a, const struct wallpaper_state *b)
{
	return ((a->url == b->url) || [a->url isEqual:b->url]) &&
	    ((a->fill == b->fill) || [a->fill isEqual:b->fill]) &&
	    a->scaling == b->scaling && a->clip == b->clip &&
	    NSEqualSizes(a->points, b->points) && a->backing == b->backing;
}

static struct wallpaper_state
state_for(NSScreen *screen)
{
	NSWorkspace *workspace = NSWorkspace.sharedWorkspace;
	NSDictionary *options = [workspace desktopImageOptionsForScreen:screen];
	struct wallpaper_state s;

	s.url = [workspace desktopImageURLForScreen:screen];
	s.fill = options[NSWorkspaceDesktopImageFillColorKey] ?:
	    NSColor.blackColor;
	s.scaling = (NSImageScaling)
	    [options[NSWorkspaceDesktopImageScalingKey] integerValue];
	s.clip = [options[NSWorkspaceDesktopImageAllowClippingKey] boolValue];
	s.points = screen.frame.size;
	s.backing = screen.backingScaleFactor;
	return s;
}

static double
scale_for(const struct wallpaper_state *s, double width, double height)
{
	double sx = s->points.width / width;
	double sy = s->points.height / height;

	switch (s->scaling) {
	case NSImageScaleNone:
		return 1;
	case NSImageScaleProportionallyDown:
		return fmin(s->clip ? fmax(sx, sy) : fmin(sx, sy), 1);
	case NSImageScaleAxesIndependently:
		return fmax(sx, sy);
	default:
		return s->clip ? fmax(sx, sy) : fmin(sx, sy);
	}
}

static CGImageRef
decode_image(const struct wallpaper_state *s)
{
	CGImageSourceRef source;
	NSDictionary *properties, *thumbnail, *full;
	double width, height, longest;
	CGImageRef image = NULL;

	if (!s->url)
		return NULL;
	source = CGImageSourceCreateWithURL((__bridge CFURLRef)s->url, NULL);
	if (!source)
		return NULL;
	properties = CFBridgingRelease(
	    CGImageSourceCopyPropertiesAtIndex(source, 0, NULL));
	width = [properties[(id)kCGImagePropertyPixelWidth] doubleValue];
	height = [properties[(id)kCGImagePropertyPixelHeight] doubleValue];
	if (width > 0 && height > 0) {
		longest = fmax(width, height) * scale_for(s, width, height) *
		    s->backing;
		thumbnail = @{
			(id)kCGImageSourceCreateThumbnailFromImageAlways: @YES,
			(id)kCGImageSourceCreateThumbnailWithTransform: @YES,
			(id)kCGImageSourceShouldCacheImmediately: @YES,
			(id)kCGImageSourceThumbnailMaxPixelSize:
			    @(ceil(longest)),
		};
		full = @{(id)kCGImageSourceShouldCacheImmediately: @YES};
		image = longest < fmax(width, height) ?
		    CGImageSourceCreateThumbnailAtIndex(source, 0,
		    (__bridge CFDictionaryRef)thumbnail) :
		    CGImageSourceCreateImageAtIndex(source, 0,
		    (__bridge CFDictionaryRef)full);
	}
	CFRelease(source);
	return image;
}

static NSString *
gravity_for(const struct wallpaper_state *s, CGImageRef image)
{
	double w, h;

	switch (s->scaling) {
	case NSImageScaleAxesIndependently:
		return kCAGravityResize;
	case NSImageScaleNone:
		return kCAGravityCenter;
	case NSImageScaleProportionallyDown:
		w = CGImageGetWidth(image) / s->backing;
		h = CGImageGetHeight(image) / s->backing;
		if (w <= s->points.width && h <= s->points.height)
			return kCAGravityCenter;
		return s->clip ? kCAGravityResizeAspectFill :
		    kCAGravityResizeAspect;
	default:
		return s->clip ? kCAGravityResizeAspectFill :
		    kCAGravityResizeAspect;
	}
}

@interface MAK4WallpaperWindow : NSWindow
@property(nonatomic) CGDirectDisplayID display;
@property(nonatomic) NSUInteger generation;
@end

@implementation MAK4WallpaperWindow {
	struct wallpaper_state _shown;
	int _hasState;
}

- (BOOL)canBecomeKeyWindow
{
	return NO;
}

- (BOOL)canBecomeMainWindow
{
	return NO;
}

- (void)apply:(NSScreen *)screen queue:(dispatch_queue_t)queue
{
	struct wallpaper_state next;
	NSUInteger generation;
	CALayer *layer;
	__weak MAK4WallpaperWindow *weak = self;

	if (!NSEqualRects(self.frame, screen.frame))
		[self setFrame:screen.frame display:NO];
	next = state_for(screen);
	if (_hasState && states_equal(&next, &_shown))
		return;
	_shown = next;
	_hasState = 1;
	generation = ++self.generation;
	layer = self.contentView.layer;
	[CATransaction begin];
	[CATransaction setDisableActions:YES];
	layer.backgroundColor = [next.fill
	    colorUsingColorSpace:NSColorSpace.sRGBColorSpace].CGColor ?:
	    NSColor.blackColor.CGColor;
	[CATransaction commit];
	dispatch_async(queue, ^{
		CGImageRef image = decode_image(&next);

		dispatch_async(dispatch_get_main_queue(), ^{
			MAK4WallpaperWindow *window = weak;
			CALayer *target;

			if (window && window.generation == generation) {
				[CATransaction begin];
				[CATransaction setDisableActions:YES];
				target = window.contentView.layer;
				target.contents = (__bridge id)image;
				target.contentsScale =
				    next.scaling == NSImageScaleNone ?
				    1 : next.backing;
				target.contentsGravity = image ?
				    gravity_for(&next, image) :
				    kCAGravityResize;
				[CATransaction commit];
				fprintf(stderr, "mak4-wallpaper: display %u "
				    "shows %s (%zux%zu px, %s)\n",
				    window.display,
				    next.url.path.UTF8String ?:
				    "(fill colour)",
				    image ? CGImageGetWidth(image) : 0,
				    image ? CGImageGetHeight(image) : 0,
				    target.contentsGravity.UTF8String);
			}
			if (image)
				CGImageRelease(image);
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
	int _pending;
}

- (instancetype)init
{
	dispatch_queue_attr_t attr;

	if ((self = [super init])) {
		_windows = [NSMutableDictionary new];
		_observers = [NSMutableArray new];
		attr = dispatch_queue_attr_make_with_qos_class(
		    DISPATCH_QUEUE_SERIAL, QOS_CLASS_UTILITY, 0);
		_decoder = dispatch_queue_create("org.mak4.wallpaper.decode",
		    attr);
	}
	return self;
}

- (MAK4WallpaperWindow *)windowFor:(NSScreen *)screen
{
	MAK4WallpaperWindow *window;
	NSView *view;

	window = [[MAK4WallpaperWindow alloc]
	    initWithContentRect:screen.frame
	    styleMask:NSWindowStyleMaskBorderless
	    backing:NSBackingStoreBuffered defer:NO];
	window.releasedWhenClosed = NO;
	window.hidesOnDeactivate = NO;
	window.hasShadow = NO;
	window.opaque = YES;
	window.backgroundColor = NSColor.blackColor;
	window.level = CGWindowLevelForKey(kCGDesktopWindowLevelKey) - 1;
	window.ignoresMouseEvents = YES;
	window.animationBehavior = NSWindowAnimationBehaviorNone;
	window.collectionBehavior =
	    NSWindowCollectionBehaviorCanJoinAllSpaces |
	    NSWindowCollectionBehaviorStationary |
	    NSWindowCollectionBehaviorIgnoresCycle |
	    NSWindowCollectionBehaviorFullScreenAuxiliary;
	view = [[NSView alloc] initWithFrame:
	    NSMakeRect(0, 0, NSWidth(screen.frame), NSHeight(screen.frame))];
	view.wantsLayer = YES;
	view.layerContentsRedrawPolicy = NSViewLayerContentsRedrawNever;
	view.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
	window.contentView = view;
	window.display =
	    [screen.deviceDescription[@"NSScreenNumber"] unsignedIntValue];
	[window orderBack:nil];
	return window;
}

- (void)refresh
{
	NSMutableSet *present = [NSMutableSet new];
	NSNumber *key;
	MAK4WallpaperWindow *window;

	_pending = 0;
	for (NSScreen *screen in NSScreen.screens) {
		key = screen.deviceDescription[@"NSScreenNumber"];
		if (!key)
			continue;
		[present addObject:key];
		window = _windows[key];
		if (!window) {
			window = [self windowFor:screen];
			_windows[key] = window;
		}
		[window apply:screen queue:_decoder];
	}
	for (key in _windows.allKeys) {
		if (![present containsObject:key]) {
			[_windows[key] orderOut:nil];
			[_windows[key] close];
			[_windows removeObjectForKey:key];
		}
	}
}

- (void)schedule
{
	__weak MAK4WallpaperHost *weak = self;

	if (_pending)
		return;
	_pending = 1;
	dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 100 * NSEC_PER_MSEC),
	    dispatch_get_main_queue(), ^{
		[weak refresh];
	});
}

- (void)watchStore
{
	NSString *store = [NSHomeDirectory() stringByAppendingPathComponent:
	    @"Library/Application Support/com.apple.wallpaper/Store"];
	int fd = open(store.fileSystemRepresentation, O_EVTONLY | O_CLOEXEC);
	__weak MAK4WallpaperHost *weak = self;

	if (fd < 0)
		return;
	_store = dispatch_source_create(DISPATCH_SOURCE_TYPE_VNODE,
	    (uintptr_t)fd, DISPATCH_VNODE_WRITE | DISPATCH_VNODE_EXTEND,
	    dispatch_get_main_queue());
	dispatch_source_set_event_handler(_store, ^{
		[weak schedule];
	});
	dispatch_source_set_cancel_handler(_store, ^{
		close(fd);
	});
	dispatch_resume(_store);
}

- (void)start
{
	__weak MAK4WallpaperHost *weak = self;
	NSNotificationCenter *workspace;
	NSArray *names;

	[self refresh];
	[_observers addObject:[NSNotificationCenter.defaultCenter
	    addObserverForName:NSApplicationDidChangeScreenParametersNotification
	    object:nil queue:NSOperationQueue.mainQueue
	    usingBlock:^(NSNotification *note) {
		(void)note;
		[weak schedule];
	}]];
	workspace = NSWorkspace.sharedWorkspace.notificationCenter;
	names = @[
		NSWorkspaceActiveSpaceDidChangeNotification,
		NSWorkspaceDidWakeNotification,
	];
	for (NSString *name in names) {
		[_observers addObject:[workspace addObserverForName:name
		    object:nil queue:NSOperationQueue.mainQueue
		    usingBlock:^(NSNotification *note) {
			(void)note;
			[weak schedule];
		}]];
	}
	[self watchStore];
	fprintf(stderr, "mak4-wallpaper: %lu display(s) at window level %ld\n",
	    (unsigned long)_windows.count,
	    (long)CGWindowLevelForKey(kCGDesktopWindowLevelKey) - 1);
}

- (void)stop
{
	id observer;
	MAK4WallpaperWindow *window;

	for (observer in _observers) {
		[NSNotificationCenter.defaultCenter removeObserver:observer];
		[NSWorkspace.sharedWorkspace.notificationCenter
		    removeObserver:observer];
	}
	[_observers removeAllObjects];
	if (_store) {
		dispatch_source_cancel(_store);
		_store = nil;
	}
	for (window in _windows.allValues) {
		[window orderOut:nil];
		[window close];
	}
	[_windows removeAllObjects];
}

@end

int
main(int argc, char **argv)
{
	static const int numbers[] = {SIGINT, SIGTERM, SIGHUP};

	@autoreleasepool {
		double duration = argc >= 2 ? atof(argv[1]) : 0;
		MAK4WallpaperHost *host;
		NSMutableArray *signals = [NSMutableArray new];
		void (^stop)(void);
		size_t i;

		[NSApplication sharedApplication];
		[NSApp setActivationPolicy:
		    NSApplicationActivationPolicyProhibited];
		host = [MAK4WallpaperHost new];
		[host start];
		stop = ^{
			[NSApp stop:nil];
			[NSApp postEvent:[NSEvent
			    otherEventWithType:NSEventTypeApplicationDefined
			    location:NSZeroPoint modifierFlags:0 timestamp:0
			    windowNumber:0 context:nil subtype:0 data1:0
			    data2:0] atStart:NO];
		};
		for (i = 0; i < sizeof(numbers) / sizeof(*numbers); i++) {
			dispatch_source_t source;

			signal(numbers[i], SIG_IGN);
			source = dispatch_source_create(
			    DISPATCH_SOURCE_TYPE_SIGNAL,
			    (uintptr_t)numbers[i], 0,
			    dispatch_get_main_queue());
			dispatch_source_set_event_handler(source, stop);
			dispatch_resume(source);
			[signals addObject:source];
		}
		if (duration > 0) {
			[NSRunLoop.mainRunLoop addTimer:
			    [NSTimer timerWithTimeInterval:duration repeats:NO
			    block:^(NSTimer *t) {
				(void)t;
				stop();
			}] forMode:NSRunLoopCommonModes];
		}
		[NSApp run];
		[host stop];
		for (dispatch_source_t source in signals)
			dispatch_source_cancel(source);
	}
	return 0;
}
