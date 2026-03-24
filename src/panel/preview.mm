#import "preview.hpp"
#include "clock-renderer.hpp"
#include "row-geometry.hpp"
#include "../menubar/panel-image.hpp"
#include "../menubar/panel-geometry.hpp"
#include "../dock/frame.hpp"
#include <csignal>

@implementation MAK4PanelPreview {
 MAK4DockItems *_model;
 MAK4TaskApplet *_tasks;
 std::string _assets;
 kdePanel::Insets _margins;
 panelClock::Renderer _clock;
 NSImage *_background;
 NSString *_lastImageError;
 NSSize _backgroundSize;
 CGFloat _backgroundScale,_clockEnd;
 NSAccessibilityElement *_clockElement;
 id _subscription;
 NSMutableArray *_observers;
 id _wakeObserver;
 NSTimer *_minute;
 BOOL _contentFits,_clockFits;
}
- (instancetype)initWithRoot:(NSString *)root model:(MAK4DockItems *)model {
 if((self=[super initWithFrame:NSMakeRect(0,0,800,24)])){
  _model=model;_assets=[root stringByAppendingPathComponent:@"assets/oxygen-panel"].UTF8String;
  std::string error;double fixed[4];need(menuPanel::margins(_assets,"top",fixed,error),error);
  _margins={(int)std::lround(fixed[0]),(int)std::lround(fixed[1]),(int)std::lround(fixed[2]),(int)std::lround(fixed[3])};
  _tasks=[[MAK4TaskApplet alloc] initWithAssets:[root stringByAppendingPathComponent:@"assets/oxygen-tasks"] model:model];
  _tasks.finderIcon=[[NSImage alloc] initWithContentsOfFile:[root stringByAppendingPathComponent:@"assets/oxygen/apps/kde/256.png"]];
  _tasks.activationFailed=^(NSError *error){fprintf(stderr,"Panel action: %s\n",error.localizedDescription.UTF8String);};
  [self addSubview:_tasks];
  _tasks.items=model.items;
  _clockElement=[NSAccessibilityElement accessibilityElementWithRole:NSAccessibilityStaticTextRole frame:NSZeroRect label:@"Clock" parent:self];
  _clock.enabled=true;_clock.font=[NSFont menuBarFontOfSize:14];_clock.foreground=NSColor.whiteColor;
  self.accessibilityRole=NSAccessibilityGroupRole;self.accessibilityLabel=@"Oxygen panel preview";
 }
 return self;
}
- (MAK4TaskApplet *)taskApplet{return _tasks;}
- (void)setRenderingScale:(CGFloat)scale{NSParameterAssert(scale==0 || scale==1 || scale==2);if(_renderingScale==scale)return;_renderingScale=scale;_tasks.renderingScale=scale;self.needsLayout=YES;}
- (BOOL)contentFits{return _contentFits;}
- (void)setFrameSize:(NSSize)size {[super setFrameSize:size];self.needsLayout=YES;}
- (void)viewDidChangeBackingProperties {[super viewDidChangeBackingProperties];self.needsLayout=YES;}
- (kdePanel::Geometry)updateMetrics {
 double width=NSWidth(self.bounds),height=NSHeight(self.bounds);
 kdePanel::Config config;config.thickness=(int)std::lround(height);
 auto geometry=kdePanel::layout(config,{0,0,(int)std::lround(width),std::max(900,(int)height*2)},0,_margins);
 double contentHeight=height-geometry.content.top-geometry.content.bottom;
 if(_clock.contentHeight!=contentHeight){_clock.contentHeight=contentHeight;_clock.contentBottom=geometry.content.bottom;_clock.build();}
 NSSize size=_tasks.frame.size;size.height=contentHeight;
 if(!NSEqualSizes(size,_tasks.frame.size))[_tasks setFrameSize:size];
 return geometry;
}
- (NSSize)intrinsicContentSize {
 auto geometry=[self updateMetrics];
 auto slots=panelRow::layout(1e9,{0,_tasks.intrinsicContentSize.width,0,_clock.content.width});
 return NSMakeSize(ceil(slots.required)+geometry.content.left+geometry.content.right,NSHeight(self.bounds));
}
- (void)layout {
 [super layout];double width=NSWidth(self.bounds),height=NSHeight(self.bounds);if(width<=0 || height<20)return;
 auto geometry=[self updateMetrics];double contentHeight=_clock.contentHeight;
 double available=width-geometry.content.left-geometry.content.right;
 auto slots=panelRow::layout(available,{0,_tasks.intrinsicContentSize.width,0,_clock.content.width});
 if(_contentFits && !slots.fits)fputs("Panel tasks no longer fit; controls are withheld until enough width is available.\n",stderr);
 _contentFits=slots.fits;_clockFits=panelRow::layout(available,{0,0,0,_clock.content.width}).fits;
 // The shared allocator rejects overflow; the test host never overlaps applets.
 _tasks.hidden=!_contentFits;
 if(_contentFits){
  NSRect frame=NSMakeRect(geometry.content.left+slots.tasks.x,geometry.content.bottom,slots.tasks.width,contentHeight);
  if(!NSEqualRects(frame,_tasks.frame))_tasks.frame=frame;
 }
 _clockEnd=geometry.content.right;
 _clockElement.accessibilityValue=[NSString stringWithFormat:@"%@ %@",_clock.dateText ?: @"",_clock.timeText ?: @""];
 _clockElement.accessibilityFrameInParentSpace=NSMakeRect(width-_clockEnd-_clock.content.width,geometry.content.bottom,_clock.content.width,contentHeight);
 CGFloat scale=self.renderingScale ?: self.window.backingScaleFactor ?: NSScreen.mainScreen.backingScaleFactor;
 if(scale!=1 && scale!=2)scale=2;
 if(!_background || !NSEqualSizes(_backgroundSize,self.bounds.size) || _backgroundScale!=scale){
  std::string error;CGImageRef image=menuPanel::image(_assets,"top",geometry.borders,width,height,scale,error);
  if(!image){
   NSString *message=[NSString stringWithUTF8String:error.c_str()];
   if(![_lastImageError isEqual:message])fprintf(stderr,"Panel artwork: %s\n",error.c_str());
   _lastImageError=message;_background=nil;_tasks.hidden=YES;_contentFits=NO;_clockFits=NO;self.accessibilityChildren=@[];self.needsDisplay=YES;return;
  }
  _lastImageError=nil;
  _background=[[NSImage alloc] initWithCGImage:image size:self.bounds.size];CGImageRelease(image);
  _backgroundSize=self.bounds.size;_backgroundScale=scale;
 }
 NSMutableArray *children=[NSMutableArray new];if(_contentFits)[children addObject:_tasks];if(_clockFits)[children addObject:_clockElement];self.accessibilityChildren=children;
 self.needsDisplay=YES;
}
- (void)drawRect:(NSRect)dirty {
 [_background drawInRect:self.bounds fromRect:NSZeroRect operation:NSCompositingOperationSourceOver fraction:1];
 if(_clockFits)_clock.draw(NSGraphicsContext.currentContext.CGContext,self.bounds,dirty,_clockEnd);
}
- (void)scheduleMinute {
 [_minute invalidate];_minute=nil;if(!_subscription)return;
 double now=NSDate.date.timeIntervalSince1970;
 __weak MAK4PanelPreview *weak=self;
 _minute=[NSTimer timerWithTimeInterval:std::max(.05,60-fmod(now,60)) repeats:NO block:^(NSTimer *){
  MAK4PanelPreview *owner=weak;if(!owner)return;[owner clockChanged];
 }];
 [NSRunLoop.mainRunLoop addTimer:_minute forMode:NSRunLoopCommonModes];
}
- (void)clockChanged {_clock.build();self.needsLayout=YES;[self scheduleMinute];}
- (void)start {
 if(_subscription)return;__weak MAK4PanelPreview *weak=self;
 _subscription=[_model subscribe:^(NSArray *items,NSUInteger){MAK4PanelPreview *owner=weak;if(owner){owner->_tasks.items=items;owner.needsLayout=YES;}}];
 _observers=[NSMutableArray new];
 for(NSString *name in @[NSCurrentLocaleDidChangeNotification,NSSystemTimeZoneDidChangeNotification,NSSystemClockDidChangeNotification])
  [_observers addObject:[NSNotificationCenter.defaultCenter addObserverForName:name object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *){[weak clockChanged];}]];
 _wakeObserver=[NSWorkspace.sharedWorkspace.notificationCenter addObserverForName:NSWorkspaceDidWakeNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *){[weak clockChanged];}];
 [self clockChanged];
}
- (void)stop {
 if(_subscription){[_model unsubscribe:_subscription];_subscription=nil;}
 [_minute invalidate];_minute=nil;
 for(id observer in _observers)[NSNotificationCenter.defaultCenter removeObserver:observer];_observers=nil;
 if(_wakeObserver)[NSWorkspace.sharedWorkspace.notificationCenter removeObserver:_wakeObserver];_wakeObserver=nil;
}
- (void)dealloc {
 if(_subscription)[_model unsubscribe:_subscription];[_minute invalidate];
 for(id observer in _observers)[NSNotificationCenter.defaultCenter removeObserver:observer];
 if(_wakeObserver)[NSWorkspace.sharedWorkspace.notificationCenter removeObserver:_wakeObserver];
}
@end

int runPanelPreview(NSString *root,int height,double duration){
 need(height>=20 && height<=256,"Preview height must be 20..256 points");
 [NSApplication sharedApplication];[NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
 NSScreen *screen=NSScreen.mainScreen;need(screen!=nil,"No display available");
 NSRect visible=screen.visibleFrame;
 MAK4DockItems *model=[MAK4DockItems new];
 MAK4PanelPreview *view=[[MAK4PanelPreview alloc] initWithRoot:root model:model];
 NSRect frame=NSMakeRect(NSMinX(visible),NSMaxY(visible)-height,NSWidth(visible),height);
 NSPanel *window=[[NSPanel alloc] initWithContentRect:frame styleMask:NSWindowStyleMaskBorderless|NSWindowStyleMaskNonactivatingPanel backing:NSBackingStoreBuffered defer:NO];
 window.releasedWhenClosed=NO;window.hidesOnDeactivate=NO;window.opaque=NO;window.backgroundColor=NSColor.clearColor;window.hasShadow=NO;
 window.level=NSFloatingWindowLevel;window.collectionBehavior=NSWindowCollectionBehaviorMoveToActiveSpace|NSWindowCollectionBehaviorFullScreenAuxiliary|NSWindowCollectionBehaviorIgnoresCycle;
 window.contentView=view;[view start];[view layoutSubtreeIfNeeded];
 if(!view.contentFits){[view stop];[window close];fputs("Panel tasks do not fit this display at the requested height. Try a smaller height.\n",stderr);return 1;}
 // Changes in display configuration reposition this temporary strip below the
 // native menu bar. No screen reservation or system preference is changed.
 NSNumber *display=screen.deviceDescription[@"NSScreenNumber"];
 id observer=[NSNotificationCenter.defaultCenter addObserverForName:NSApplicationDidChangeScreenParametersNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *){
  NSScreen *target=nil;for(NSScreen *candidate in NSScreen.screens)if([candidate.deviceDescription[@"NSScreenNumber"] isEqual:display]){target=candidate;break;}
  target=target ?: NSScreen.mainScreen;if(!target)return;
  NSRect area=target.visibleFrame;[window setFrame:NSMakeRect(NSMinX(area),NSMaxY(area)-height,NSWidth(area),height) display:YES];view.needsLayout=YES;
 }];
 auto oldInt=signal(SIGINT,SIG_IGN),oldTerm=signal(SIGTERM,SIG_IGN),oldHup=signal(SIGHUP,SIG_IGN);
 auto stop=^{
  [NSApp stop:nil];
  // Wake an idle AppKit event wait so stop works without an input event.
  [NSApp postEvent:[NSEvent otherEventWithType:NSEventTypeApplicationDefined location:NSZeroPoint modifierFlags:0 timestamp:0 windowNumber:0 context:nil subtype:0 data1:0 data2:0] atStart:NO];
 };
 dispatch_source_t interrupt=dispatch_source_create(DISPATCH_SOURCE_TYPE_SIGNAL,SIGINT,0,dispatch_get_main_queue());
 dispatch_source_t terminate=dispatch_source_create(DISPATCH_SOURCE_TYPE_SIGNAL,SIGTERM,0,dispatch_get_main_queue());
 dispatch_source_t hangup=dispatch_source_create(DISPATCH_SOURCE_TYPE_SIGNAL,SIGHUP,0,dispatch_get_main_queue());
 dispatch_source_set_event_handler(hangup,stop);dispatch_resume(hangup);
 dispatch_source_set_event_handler(interrupt,stop);dispatch_source_set_event_handler(terminate,stop);
 dispatch_resume(interrupt);dispatch_resume(terminate);
 NSTimer *expiry=nil;
 if(duration>0){expiry=[NSTimer timerWithTimeInterval:duration repeats:NO block:^(NSTimer *){stop();}];[NSRunLoop.mainRunLoop addTimer:expiry forMode:NSRunLoopCommonModes];}
 [window orderFrontRegardless];
 fputs("Oxygen task/clock preview is running below the native menu bar.\nClick an app to open/reopen; Command-click a file target to reveal it in Finder.\nStop with Ctrl-C in this terminal. Native Dock/menu/status services remain active.\n",stderr);
 // AppKit owns input and idles between events. Signals and the optional one-shot
 // expiry wake the same loop; there is no periodic exit/model polling.
 [NSApp run];
 [expiry invalidate];dispatch_source_cancel(interrupt);dispatch_source_cancel(terminate);dispatch_source_cancel(hangup);
 [NSNotificationCenter.defaultCenter removeObserver:observer];
 [view stop];[window orderOut:nil];[window close];
 signal(SIGINT,oldInt);signal(SIGTERM,oldTerm);signal(SIGHUP,oldHup);menuPanel::clear();return 0;
}
