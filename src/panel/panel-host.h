/*
 * Requires ApplicationServices, AppKit and stdint.h in Objective-C, or
 * ApplicationServices, objc/runtime.h and stdint.h in C.
 */
#ifdef __OBJC__
#import <AppKit/AppKit.h>
#import <ApplicationServices/ApplicationServices.h>

extern AXError (*mak4_panel_host_ax_copy)(AXUIElementRef, CFStringRef,
                                          CFTypeRef *);

@interface MAK4PanelHost : NSObject
@property(nonatomic, readonly) BOOL overviewActive;
@property(nonatomic, readonly) BOOL menubarOnly;
@property(nonatomic) BOOL coordinatesStatus;
@property(nonatomic) BOOL ownsSessionEndpoint;

- (instancetype)initWithRoot:(NSString *)root
	       configuration:(NSDictionary *)configuration;
- (instancetype)initWithRoot:(NSString *)root
	       configuration:(NSDictionary *)configuration
		 menubarOnly:(BOOL)menubarOnly;
- (void)start;
- (void)stop;
- (NSString *)status;
- (NSString *)fadeWindows;
- (void)publishFadeWindows;
- (void)revealSpace:(uint64_t)space;
- (void)remoteChanged:(NSString *)message kind:(NSString *)kind;
- (NSString *)snapshot:(NSString *)directory;
- (void)repairDock:(NSRunningApplication *)app;

- (void)buildWindows;
- (void)layoutPanels;
- (void)postStatusLayout;
- (void)updateFallback:(pid_t)pid;
- (void)statusItemsChanged;
- (void)scheduleMeasure;
- (void)scheduleRevealMeasure;
- (void)scheduleFrameRefresh;
- (void)scheduleFrameRefreshWithCoverage:(BOOL)changed;
- (void)measure;
- (void)adoptDesktop:(NSString *)key;
- (void)setTouching:(BOOL)touching;
- (void)updateTouching:(NSArray *)coverage;
- (void)watchOwner:(pid_t)pid;
- (void)statusChanged:(NSString *)object;
- (void)menuChanged:(NSString *)object;
- (void)beginStatusStartup;
- (void)readTrayPixels;
- (void)startTrayPixels;
- (double)statusTotal;
@end
#else
extern AXError (*mak4_panel_host_ax_copy)(AXUIElementRef, CFStringRef,
                                          CFTypeRef *);
Class mak4_panel_host_class(void);
#endif
