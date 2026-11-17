#import "preview.hpp"
#include "clock-renderer.hpp"
#include "row-geometry.h"
#include "presentation-cache.h"
#include "preview-metrics.h"
#include "../menubar/panel-image.hpp"
#include "../menubar/panel-geometry.h"
#include "../menubar/surface-config.hpp"
#include "../menubar/space-windows.hpp"
#include "../dock/frame.hpp"
#include <csignal>

@interface MAK4PanelClockView : NSView {
@public panelClock::Renderer *renderer;
}
@end
@implementation MAK4PanelClockView
- (NSView *)hitTest:(NSPoint)point{(void)point;return nil;}
- (BOOL)isAccessibilityElement{return NO;}
- (void)drawRect:(NSRect)dirty{if(renderer)renderer->draw(NSGraphicsContext.currentContext.CGContext,self.bounds,dirty);}
@end

@interface MAK4PanelPreview (Metrics)
- (void)resolveGeometry:(struct mak4_preview_geometry *)out width:(double)width height:(double)height;
@end

static void resolveGeometry(void *context,double width,double height,struct mak4_preview_geometry *out){
 [(__bridge MAK4PanelPreview *)context resolveGeometry:out width:width height:height];
}

@implementation MAK4PanelPreview {
 MAK4DockItems *_model;
 MAK4TaskApplet *_tasks;
 std::string _assets;
 NSString *_defaultPanelAssets,*_defaultTaskAssets;
 mak4_panel_insets _margins;
 panelClock::Renderer _clock;
 MAK4PanelClockView *_clockView;
 NSImage *_background;
 NSString *_lastImageError;
 NSSize _backgroundSize;
 NSRect _backgroundRect;
 CGFloat _backgroundScale,_clockEnd,_menuStart;
 NSAccessibilityElement *_clockElement;
 mak4_clock_label _clockLabel;
 mak4_preview_metrics _metrics;
 mak4_preview_clock _clockPaint;
 mak4_row_cache _row;
 id _subscription;
 NSMutableArray *_observers;
 id _wakeObserver;
 NSTimer *_minute;
 NSUInteger _clockGeneration;
 BOOL _clockDirty;
 BOOL _contentFits,_clockFits;
}
static NSImage *sharedFinderIcon(NSString *path){
 static NSString *cachedPath;
 static NSImage *cachedIcon;
 if(cachedIcon && [cachedPath isEqual:path])return cachedIcon;
 cachedIcon=[[NSImage alloc] initWithContentsOfFile:path];
 cachedPath=[path copy];
 return cachedIcon;
}
- (instancetype)initWithRoot:(NSString *)root model:(MAK4DockItems *)model {
 if((self=[super initWithFrame:NSMakeRect(0,0,800,24)])){
  _model=model;_defaultPanelAssets=[root stringByAppendingPathComponent:@"assets/panel"];
  _defaultTaskAssets=[root stringByAppendingPathComponent:@"assets/tasks"];
  _assets=_defaultPanelAssets.UTF8String;
  std::string error;double fixed[4];need(menuPanel::margins(_assets,"top",fixed,error),error);
  _margins={(int)std::lround(fixed[0]),(int)std::lround(fixed[1]),(int)std::lround(fixed[2]),(int)std::lround(fixed[3])};
  _tasks=[[MAK4TaskApplet alloc] initWithAssets:[root stringByAppendingPathComponent:@"assets/tasks"] model:model];
  _tasks.colorsFile=[root stringByAppendingPathComponent:@"assets/tray/colors"];
  _tasks.finderIcon=sharedFinderIcon([root stringByAppendingPathComponent:@"assets/icons/apps/kde/256.png"]);
  _tasks.activationFailed=^(NSError *error){fprintf(stderr,"Panel action: %s\n",error.localizedDescription.UTF8String);};
  [self addSubview:_tasks];
  _tasks.items=model.items;
  NSAccessibilityElement *clock=[NSAccessibilityElement new];clock.accessibilityRole=NSAccessibilityStaticTextRole;
  clock.accessibilityLabel=@"Clock";clock.accessibilityParent=self;
  _clockElement=clock;
  _clock.enabled=true;_clock.setFont((__bridge CTFontRef)[NSFont menuBarFontOfSize:14]);_clock.setForeground(NSColor.whiteColor.CGColor);
  _clockView=[MAK4PanelClockView new];_clockView->renderer=&_clock;_clockView.wantsLayer=YES;[self addSubview:_clockView];
  _drawsChrome=YES;_drawsBackground=YES;
  self.accessibilityRole=NSAccessibilityGroupRole;self.accessibilityLabel=@"Oxygen panel preview";
 }
 return self;
}
- (MAK4TaskApplet *)taskApplet{return _tasks;}
- (void)setRenderingScale:(CGFloat)scale{NSParameterAssert(scale==0 || scale==1 || scale==2);if(_renderingScale==scale)return;_renderingScale=scale;_tasks.renderingScale=scale;self.needsLayout=YES;}
- (BOOL)contentFits{return _contentFits;}
- (NSArray *)accessibilityChildren {
 if(menuSpaces::target(self.window).space && !self.window.onActiveSpace)return @[];
 return [super accessibilityChildren];
}
- (CGFloat)menuStart{return _menuStart;}
- (NSRect)tasksFrame{return _tasks.superview?_tasks.frame:NSZeroRect;}
- (void)setDrawsChrome:(BOOL)value{_drawsChrome=value;self.drawsBackground=value;[self invalidateIntrinsicContentSize];self.needsLayout=YES;self.needsDisplay=YES;}
- (void)setDrawsBackground:(BOOL)value{if(_drawsBackground==value)return;_drawsBackground=value;_background=nil;self.needsLayout=YES;self.needsDisplay=YES;}
- (void)setSurfaceConfiguration:(NSDictionary *)value{
 if([_surfaceConfiguration isEqual:value])return;
 NSString *panel=value[@"panelAssets"] ?: _defaultPanelAssets;
 std::string error;double fixed[4];
 need(menuPanel::margins(panel.UTF8String,[value[@"location"] isEqual:@"bottom"]?"bottom":"top",fixed,error),error);
 _tasks.assetsDirectory=value[@"taskAssets"] ?: _defaultTaskAssets;
 _assets=panel.UTF8String;
 _margins={(int)std::lround(fixed[0]),(int)std::lround(fixed[1]),(int)std::lround(fixed[2]),(int)std::lround(fixed[3])};
 _surfaceConfiguration=[value copy];_metrics.valid=0;_background=nil;[self invalidateIntrinsicContentSize];self.needsLayout=YES;self.needsDisplay=YES;
}
- (void)setMenuEnd:(CGFloat)value{if(_menuEnd==value)return;_menuEnd=value;self.needsLayout=YES;}
- (void)setStatusStart:(CGFloat)value{if(_statusStart==value)return;_statusStart=value;self.needsLayout=YES;}
- (void)setStatusWidth:(CGFloat)value{if(_statusWidth==value)return;_statusWidth=value;self.needsLayout=YES;}
// Row widths in content coordinates. Measured menu/status edges become slots so
// the shared allocator never places tasks under another owner's applets.
- (mak4_row_widths)widths:(const mak4_preview_geometry &)geometry {
 double width=NSWidth(self.bounds),left=geometry.content.left,right=width-geometry.content.right;
 mak4_row_widths w={};w.tasks=_tasks.intrinsicContentSize.width;
 if(_drawsChrome)w.clock=_clock.content.width;
 if(_menuEnd>left)w.menu=_menuEnd-left;
 if(_statusWidth>0)w.status=_statusWidth;
 else if(_statusStart>0 && _statusStart<right)w.status=right-_statusStart;
 return w;
}
- (const mak4_row_cache *)row:(const mak4_preview_geometry &)geometry {
 double available=NSWidth(self.bounds)-geometry.content.left-geometry.content.right;
 return mak4_row_get(&_row,available,[self widths:geometry],_tasks.minimumContentWidth);
}
- (void)setFrameSize:(NSSize)size {[super setFrameSize:size];self.needsLayout=YES;}
- (void)viewDidChangeBackingProperties {[super viewDidChangeBackingProperties];self.needsLayout=YES;}
- (void)resolveGeometry:(struct mak4_preview_geometry *)out width:(double)width height:(double)height {
 mak4_panel_config config=menuSurface::panelConfig(_surfaceConfiguration ?: @{});
 config.thickness=(int)std::lround(height)-(config.floating?2*int(std::round(MAK4_PANEL_FLOATING_GAP*config.floatingness)):0);
 auto geometry=mak4_panel_layout(config,{0,0,(int)std::lround(width),std::max(900,(int)height*2)},0,_margins,0);
 out->frame={geometry.frame.x,geometry.frame.y,geometry.frame.w,geometry.frame.h};
 out->content={geometry.content.left,geometry.content.top,geometry.content.right,geometry.content.bottom};
 out->borders=geometry.borders;
}
- (void)updateClockDisplay {
 if(mak4_preview_clock_changed(&_clockPaint,_clock.time,_clock.date,_clock.content.width,_clock.content.height,_clock.contentHeight,_clock.contentBottom))_clockView.needsDisplay=YES;
}
- (mak4_preview_geometry)updateMetrics {
 double width=NSWidth(self.bounds),height=NSHeight(self.bounds);
 auto geometry=*mak4_preview_geometry_get(&_metrics,width,height,resolveGeometry,(__bridge void *)self);
 double contentHeight=height-geometry.content.top-geometry.content.bottom;
 _clock.contentBottom=geometry.content.bottom;
 if(_clock.contentHeight!=contentHeight){_clock.contentHeight=contentHeight;_clock.build();}
 [self updateClockDisplay];
 // Task Manager declares Plasmoid.CanFillArea (main.qml:51): containment
 // getMargins() returns zero across the panel for this applet. Its task frame
 // and mouse targets reach both panel edges, including Oxygen's bottom glow.
 _tasks.launcherInset=geometry.content.top-geometry.frame.y; // min(spacingAtMinSize, fixed top)
 NSSize size=_tasks.frame.size;size.height=geometry.frame.h;
 if(!NSEqualSizes(size,_tasks.frame.size))[_tasks setFrameSize:size];
 return geometry;
}
- (NSSize)intrinsicContentSize {
 auto geometry=[self updateMetrics];
 auto row=[self row:geometry];
 return NSMakeSize(ceil(row->required)+geometry.content.left+geometry.content.right,NSHeight(self.bounds));
}
- (void)layout {
 [super layout];double width=NSWidth(self.bounds),height=NSHeight(self.bounds);if(width<=0 || height<20)return;
 auto geometry=[self updateMetrics];
 auto row=[self row:geometry];
 auto slots=row->layout;
 if(_contentFits && !slots.fits)fputs("Panel tasks no longer fit; controls are withheld until enough width is available.\n",stderr);
 _contentFits=slots.fits;_clockFits=_drawsChrome && row->clock_fits;
 // The shared allocator rejects overflow; the test host never overlaps applets.
 if(_contentFits){if(!_tasks.superview)[self addSubview:_tasks];}
 else [_tasks removeFromSuperview];
 if(_contentFits){
  NSRect frame=NSMakeRect(geometry.content.left+slots.tasks.x,height-geometry.frame.y-geometry.frame.h,slots.tasks.width,geometry.frame.h);
  if(!NSEqualRects(frame,_tasks.frame))_tasks.frame=frame;
 }
 _clockEnd=geometry.content.right;
 CGFloat menuStart=geometry.content.left+(slots.fits?(slots.menu.width>0?slots.menu.x:slots.tasks.width>0?slots.tasks.x+slots.tasks.width+4:0):0);
 if(_menuStart!=menuStart){_menuStart=menuStart;if(self.trayChanged)dispatch_async(dispatch_get_main_queue(),self.trayChanged);}
 NSRect backgroundRect=NSMakeRect(geometry.frame.x,height-geometry.frame.y-geometry.frame.h,geometry.frame.w,geometry.frame.h);
 // The background is redrawn only when its rect or image changes; a moved subview needs no parent redraw.
 BOOL redraw=!NSEqualRects(backgroundRect,_backgroundRect);_backgroundRect=backgroundRect;
 // Row allocator: the clock is the trailing slot; status sits 4 pt (smallSpacing) left of it.
 CGFloat trayRight=width-geometry.content.right-(_clockFits?_clock.content.width+4:0);
 if(trayRight!=_trayRight){_trayRight=trayRight;if(self.trayChanged)dispatch_async(dispatch_get_main_queue(),self.trayChanged);}
 _clockElement.accessibilityValue=mak4_panel_clock_label(&_clockLabel,_clock.dateText,_clock.timeText);
 _clockElement.accessibilityFrameInParentSpace=_clock.contentFrame(self.bounds,_clockEnd);
 NSRect clockFrame=NSMakeRect(width-_clockEnd-_clock.content.width,0,_clock.content.width,height);
 if(!NSEqualRects(_clockView.frame,clockFrame))_clockView.frame=clockFrame;
 if(_clockFits){if(!_clockView.superview)[self addSubview:_clockView];}
 else [_clockView removeFromSuperview];
 CGFloat scale=self.renderingScale ?: self.window.backingScaleFactor ?: NSScreen.mainScreen.backingScaleFactor;
 if(scale!=1 && scale!=2)scale=2;
 if(_drawsBackground && (!_background || !NSEqualSizes(_backgroundSize,self.bounds.size) || _backgroundScale!=scale)){
  std::string error;CGImageRef image=menuPanel::image(_assets,"top",geometry.borders,geometry.frame.w,geometry.frame.h,scale,error);
  if(!image){
   NSString *message=[NSString stringWithUTF8String:error.c_str()];
   if(![_lastImageError isEqual:message])fprintf(stderr,"Panel artwork: %s\n",error.c_str());
   _lastImageError=message;_background=nil;[_tasks removeFromSuperview];_contentFits=NO;_clockFits=NO;[_clockView removeFromSuperview];self.accessibilityChildren=@[];self.needsDisplay=YES;return;
  }
  _lastImageError=nil;
  _background=[[NSImage alloc] initWithCGImage:image size:_backgroundRect.size];CGImageRelease(image);
  _backgroundSize=self.bounds.size;_backgroundScale=scale;redraw=YES;
 }
 NSMutableArray *children=[NSMutableArray new];if(_contentFits)[children addObject:_tasks];if(_clockFits)[children addObject:_clockElement];self.accessibilityChildren=children;
 if(redraw)self.needsDisplay=YES;
}
- (BOOL)acceptsFirstMouse:(NSEvent *)event{(void)event;return YES;}
- (BOOL)wantsUpdateLayer{return !_drawsBackground;}
// Writes only a change, so a layout leaves this full-panel layer untouched.
- (void)updateLayer{if(self.layer.contents)self.layer.contents=nil;if(self.layer.backgroundColor)self.layer.backgroundColor=nil;}
- (void)drawRect:(NSRect)dirty {
 (void)dirty;
 [_background drawInRect:_backgroundRect fromRect:NSZeroRect operation:NSCompositingOperationSourceOver fraction:1];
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
- (void)clockChanged {_clock.build();[self updateClockDisplay];[self invalidateIntrinsicContentSize];self.needsLayout=YES;[self scheduleMinute];}
- (void)clockPreferencesChanged {
 if(_clockDirty || !_subscription)return;
 _clockDirty=YES;NSUInteger generation=_clockGeneration;
 __weak MAK4PanelPreview *weak=self;
 dispatch_async(dispatch_get_main_queue(),^{
  MAK4PanelPreview *owner=weak;
  if(!owner || owner->_clockGeneration!=generation)return;
  owner->_clockDirty=NO;
  if(owner->_subscription){owner->_clock.clearFormats();[owner clockChanged];}
 });
}
- (void)start {
 if(_subscription)return;__weak MAK4PanelPreview *weak=self;
 _subscription=[_model subscribe:^(NSArray *items,NSUInteger){MAK4PanelPreview *owner=weak;if(owner){owner->_tasks.items=items;owner.needsLayout=YES;}}];
 _observers=[NSMutableArray new];
 for(NSString *name in @[NSCurrentLocaleDidChangeNotification,NSSystemTimeZoneDidChangeNotification,NSSystemClockDidChangeNotification])
  [_observers addObject:[NSNotificationCenter.defaultCenter addObserverForName:name object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *){[weak clockPreferencesChanged];}]];
 _wakeObserver=[NSWorkspace.sharedWorkspace.notificationCenter addObserverForName:NSWorkspaceDidWakeNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *){[weak clockPreferencesChanged];}];
 [self clockChanged];
}
- (void)stop {
 ++_clockGeneration;_clockDirty=NO;
 if(_subscription){[_model unsubscribe:_subscription];_subscription=nil;}
 [_minute invalidate];_minute=nil;
 for(id observer in _observers)[NSNotificationCenter.defaultCenter removeObserver:observer];_observers=nil;
 if(_wakeObserver)[NSWorkspace.sharedWorkspace.notificationCenter removeObserver:_wakeObserver];_wakeObserver=nil;
}
- (void)dealloc {
 mak4_panel_clock_label_clear(&_clockLabel);
 mak4_preview_clock_clear(&_clockPaint);
 if(_subscription)[_model unsubscribe:_subscription];[_minute invalidate];
 for(id observer in _observers)[NSNotificationCenter.defaultCenter removeObserver:observer];
 if(_wakeObserver)[NSWorkspace.sharedWorkspace.notificationCenter removeObserver:_wakeObserver];
}
@end

// Runs AppKit until SIGINT/SIGTERM/SIGHUP or the optional one-shot expiry. AppKit
// owns input and idles between events; there is no periodic exit/model polling.
void runUntilStopped(double duration){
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
 [NSApp run];
 [expiry invalidate];dispatch_source_cancel(interrupt);dispatch_source_cancel(terminate);dispatch_source_cancel(hangup);
 signal(SIGINT,oldInt);signal(SIGTERM,oldTerm);signal(SIGHUP,oldHup);
}

int runPanelPreview(NSString *root,int height,double duration){
 need(height>=20 && height<=256,"Preview height must be 20..256 points");
 [NSApplication sharedApplication];[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited]; // never takes launch activation; panels still get first mouse
 NSScreen *screen=NSScreen.mainScreen;need(screen!=nil,"No display available");
 NSRect visible=screen.visibleFrame;
 MAK4DockItems *model=[MAK4DockItems new];
 MAK4PanelPreview *view=[[MAK4PanelPreview alloc] initWithRoot:root model:model];
 NSRect frame=NSMakeRect(NSMinX(visible),NSMaxY(visible)-height,NSWidth(visible),height);
 NSPanel *window=[[NSPanel alloc] initWithContentRect:frame styleMask:NSWindowStyleMaskBorderless|NSWindowStyleMaskNonactivatingPanel backing:NSBackingStoreBuffered defer:NO];
 window.releasedWhenClosed=NO;window.hidesOnDeactivate=NO;window.opaque=NO;window.backgroundColor=NSColor.clearColor;window.hasShadow=NO;
 window.level=NSFloatingWindowLevel;window.collectionBehavior=NSWindowCollectionBehaviorMoveToActiveSpace|NSWindowCollectionBehaviorFullScreenAuxiliary|NSWindowCollectionBehaviorStationary|NSWindowCollectionBehaviorIgnoresCycle;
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
 [window orderFrontRegardless];
 fputs("Oxygen task/clock preview is running below the native menu bar.\nClick an app to open/reopen; Command-click a file target to reveal it in Finder.\nStop with Ctrl-C in this terminal. Native Dock/menu/status services remain active.\n",stderr);
 runUntilStopped(duration);
 [NSNotificationCenter.defaultCenter removeObserver:observer];
 [view stop];[window orderOut:nil];[window close];
 menuPanel::clear();return 0;
}
