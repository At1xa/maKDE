// KDE 6 / Oxygen top panel replacing the macOS menu bar (and later the Dock).
// It is a standalone surface: its own Oxygen background, Global Menu (bar.mm runs
// inside each app and draws its menus above this window), task applet, status
// area and Digital Clock, at KDE's own thickness at the top of every display.
// Native services are retained until rendering shutdown is implemented. This host
// owns its compositor; layout and Space/reveal updates are event driven.
#import "preview.hpp"
#include <atomic>
#import <ApplicationServices/ApplicationServices.h>
#import <QuartzCore/QuartzCore.h>
#include "../menubar/surface-config.hpp"
#include "../menubar/panel-image.hpp"
#include "../menubar/panel-background.hpp"
#include "../menubar/native-presentation.hpp"
#include "../menubar/native-overview.hpp"
#include "../menubar/native-visibility.hpp"
#include "applet-hover.hpp"
#include "../menubar/native-menu-frames.hpp"
#include "../menubar/reveal-state.hpp"
#include "window-moves.hpp"
#include "remote-view.hpp"
#include "../dock/frame.hpp"
#include <map>
#include <string>
#include <vector>
#include <algorithm>

// Posted by bar.mm in integrated mode; object "PID END REVEAL SPACE", END in panel-local points
// (negative when the runtime retires). Sandboxed owners may post object strings.
static NSString *const menuNotification=@"org.mak4.panel.menu";

// Fallback for a frontmost app without the Global Menu runtime (excluded or
// refused injection): its native AX menu bar items, laid out like bar.mm (the
// Global Menu delegate's 6 pt margins), opened natively through AXPress.
// The Apple menu is out of scope. The app's own AX menu bar stays authoritative,
// so this view adds no duplicate accessibility elements.
@interface MAK4AXMenuView : NSView
@property(nonatomic,strong) NSFont *font;
@property(nonatomic,strong) NSColor *foreground,*highlightedText;
@property(nonatomic,copy) NSString *panelAssets;
@property(nonatomic) CGFloat contentLeft; // Plasma applet inset; titles start here
@property(nonatomic,readonly) CGFloat menuEnd;
- (void)showApplication:(pid_t)pid screen:(NSRect)screen;
- (void)clear;
- (void)cancelMenu;
- (void)finishMenuWork;
@end
@implementation MAK4AXMenuView {
 NSMutableArray *_items; // {element,title,rect,enabled}
 NSInteger _hovered;
 id _pressedElement;
 dispatch_group_t _menuWork;
 // Bumped by every cancel. A press queued before a cancel checks it and is not
 // sent; a press already in flight cannot be revoked here (AppKit opens the
 // menu later on the target's main loop, NSMenuItem accessibilityPerformAction:).
 std::atomic<unsigned long> _menuGeneration;
}
- (instancetype)initWithFrame:(NSRect)frame{if((self=[super initWithFrame:frame])){_items=[NSMutableArray new];_hovered=-1;_menuWork=dispatch_group_create();}return self;}
- (BOOL)isAccessibilityElement{return NO;}
- (BOOL)acceptsFirstMouse:(NSEvent *)event{(void)event;return YES;}
// Only titles take the mouse; tasks below keep their own input.
- (NSView *)hitTest:(NSPoint)point {
 NSPoint local=[self convertPoint:point fromView:self.superview];
 for(NSDictionary *item in _items)if(NSPointInRect(local,[item[@"rect"] rectValue]))return self;
 return nil;
}
- (CGFloat)menuEnd{NSDictionary *last=_items.lastObject;return last?NSMaxX([last[@"rect"] rectValue]):0;}
- (void)cancelMenu {
 ++_menuGeneration;
 id element=_pressedElement;_pressedElement=nil;if(!element)return;
 // AXPress may wait in the application's tracking loop. Cancel independently
 // of that request, and only the menu opened by this fallback.
 dispatch_group_async(_menuWork,dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE,0),^{
  AXUIElementRef item=(__bridge AXUIElementRef)element;
  CFTypeRef children=nullptr;
  if(AXUIElementCopyAttributeValue(item,kAXChildrenAttribute,&children)==kAXErrorSuccess && children && CFGetTypeID(children)==CFArrayGetTypeID())
   for(id child in (__bridge NSArray *)children)AXUIElementPerformAction((__bridge AXUIElementRef)child,kAXCancelAction);
  if(children)CFRelease(children);
 });
}
- (void)finishMenuWork{dispatch_group_wait(_menuWork,dispatch_time(DISPATCH_TIME_NOW,NSEC_PER_SEC));}
- (void)clear{[self cancelMenu];if(!_items.count)return;[_items removeAllObjects];_hovered=-1;[self updateTrackingAreas];self.needsDisplay=YES;}
- (void)showApplication:(pid_t)pid screen:(NSRect)screen {
 (void)screen;
 [self cancelMenu];
 [_items removeAllObjects];_hovered=-1;
 AXUIElementRef app=AXUIElementCreateApplication(pid);AXUIElementSetMessagingTimeout(app,0.5);
 CFTypeRef bar=nullptr,children=nullptr;
 if(AXUIElementCopyAttributeValue(app,kAXMenuBarAttribute,&bar)==kAXErrorSuccess && bar &&
    AXUIElementCopyAttributeValue((AXUIElementRef)bar,kAXChildrenAttribute,&children)==kAXErrorSuccess && children){
  double x=self.contentLeft;
  for(id element in (__bridge NSArray *)children){
   AXUIElementRef item=(__bridge AXUIElementRef)element;CFTypeRef title=nullptr,position=nullptr,size=nullptr,enabled=nullptr;
   AXUIElementCopyAttributeValue(item,kAXTitleAttribute,&title);AXUIElementCopyAttributeValue(item,kAXPositionAttribute,&position);
   AXUIElementCopyAttributeValue(item,kAXSizeAttribute,&size);AXUIElementCopyAttributeValue(item,kAXEnabledAttribute,&enabled);
   NSString *text=title && CFGetTypeID(title)==CFStringGetTypeID()?(__bridge NSString *)title:nil;
   if(text.length && ![text isEqual:@"Apple"]){
    // MenuDelegate.qml:57-60: menubaritem hint margins, 6 each side; no column spacing.
    double width=ceil([text sizeWithAttributes:@{NSFontAttributeName:self.font}].width)+12;
    [_items addObject:@{@"element":element,@"title":text,@"rect":[NSValue valueWithRect:NSMakeRect(x,0,width,NSHeight(self.bounds))],@"enabled":@(!enabled || CFBooleanGetValue((CFBooleanRef)enabled))}];
    x+=width;
   }
   for(CFTypeRef value:{title,position,size,enabled})if(value)CFRelease(value);
  }
 }
 if(children)CFRelease(children);if(bar)CFRelease(bar);CFRelease(app);
 [self updateTrackingAreas];self.needsDisplay=YES;
}
- (void)updateTrackingAreas {
 for(NSTrackingArea *area in self.trackingAreas)if(area.owner==self)[self removeTrackingArea:area];
 for(NSUInteger i=0;i<_items.count;++i)[self addTrackingArea:[[NSTrackingArea alloc] initWithRect:[_items[i][@"rect"] rectValue] options:NSTrackingMouseEnteredAndExited|NSTrackingActiveAlways owner:self userInfo:@{@"index":@(i)}]];
 [super updateTrackingAreas];
}
- (void)mouseEntered:(NSEvent *)event{_hovered=[event.trackingArea.userInfo[@"index"] integerValue];self.needsDisplay=YES;}
- (void)mouseExited:(NSEvent *)event{if(_hovered==[event.trackingArea.userInfo[@"index"] integerValue]){_hovered=-1;self.needsDisplay=YES;}}
- (void)drawRect:(NSRect)dirty {
 (void)dirty;
 for(NSUInteger i=0;i<_items.count;++i){
  NSDictionary *item=_items[i];NSRect rect=[item[@"rect"] rectValue];
  NSColor *text=(NSInteger)i==_hovered?self.highlightedText:self.foreground;
  NSDictionary *attributes=@{NSFontAttributeName:self.font,NSForegroundColorAttributeName:[item[@"enabled"] boolValue]?text:[self.foreground colorWithAlphaComponent:0.45]};
  NSSize size=[item[@"title"] sizeWithAttributes:attributes];
  [item[@"title"] drawAtPoint:NSMakePoint(round(NSMidX(rect)-size.width/2),round(NSMidY(rect)-size.height/2)) withAttributes:attributes];
 }
}
- (void)mouseDown:(NSEvent *)event {
 NSPoint point=[self convertPoint:event.locationInWindow fromView:nil];
 for(NSDictionary *item in _items)if(NSPointInRect(point,[item[@"rect"] rectValue]) && [item[@"enabled"] boolValue]){
  // The app tracks its native menu in its own loop; never block the panel on it.
  id element=item[@"element"];
  _pressedElement=element;
  unsigned long generation=_menuGeneration.load();
  __weak MAK4AXMenuView *weak=self;
  dispatch_group_async(_menuWork,dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE,0),^{
   MAK4AXMenuView *owner=weak;if(!owner || owner->_menuGeneration.load()!=generation)return; // withdrawn before it was sent
   // A busy owner must not hold this request for AX's default six seconds.
   AXUIElementSetMessagingTimeout((__bridge AXUIElementRef)element,1.0);
   AXError result=AXUIElementPerformAction((__bridge AXUIElementRef)element,kAXPressAction);
   if(result!=kAXErrorSuccess)fprintf(stderr,"Global menu accessibility press failed: %d\n",result);
  });
  return;
 }
}
@end

@interface MAK4PanelHost : NSObject
@property(nonatomic,readonly) BOOL overviewActive;
@property(nonatomic) BOOL coordinatesStatus;
@property(nonatomic) BOOL ownsSessionEndpoint;
- (instancetype)initWithRoot:(NSString *)root configuration:(NSDictionary *)configuration;
- (void)start;
- (void)stop;
- (NSString *)status;
- (NSString *)fadeWindows;
- (void)publishFadeWindows;
- (void)remoteChanged:(NSString *)message kind:(NSString *)kind;
- (NSString *)snapshot:(NSString *)directory;
@end

@implementation MAK4PanelHost {
 NSString *_root;
 NSDictionary *_configuration;
 MAK4DockItems *_model;
 NSMutableArray<NSPanel *> *_windows;
 std::vector<NSRect> _displays;
 NSArray<NSScreen *> *_screens;
 std::vector<menuSpaces::Target> _spaceTargets;
 NSString *_presentationKey;
 menuSurface::Background _background;
 std::map<pid_t,CGFloat> _menuEnds;
 NSArray *_spaceTopology;
 std::map<uint64_t,double> _nativeReveals;
 BOOL _running;
 unsigned long _nativeRevealEvents;
 unsigned long _nativeFrameEvents,_nativeFractionalReveals;
 BOOL _frameRefreshPending;
 nativePresentation::MenuVisibility _nativeVisibility;
 nativePresentation::MenuFrames _nativeFrames;
 std::map<std::pair<pid_t,uint64_t>,double> _ownerReveals;
 NSMutableArray *_observers,*_workspaceObservers;
 id _menuObserver;
 BOOL _measurePending;
 // Plasma's touching window (updateTouching): the AX window events that can change it, whether
 // the panel is docked now, and the 10 ms debounce in flight / elapsed.
 panelWindows::WindowMoves _moves;
 // The front app of each Space (target key), as WindowServer's per-Space front connection
 // (PKGManagedSpaceSetFrontConnection): set when an app becomes frontmost on that Space.
 std::map<std::string,pid_t> _fronts;
 NSString *_frontsSent;
 std::map<pid_t,std::string> _placementSent;
 BOOL _docked,_touchWaiting,_touchSettled;
 kdePanel::FloatingAnimation _floatingAnimation;
 BOOL _floatingFramePending;
 // The window snapshot (Background::coverage) and touching answer only change with window,
 // app, Space or display events. Reveal frames reuse them: a snapshot waits ~12 ms for pending
 // window changes, which made every fullscreen reveal frame late.
 NSArray *_coverage;
 BOOL _coverageDirty;
 unsigned long _snapshots;
 unsigned long _dockings;
 NSUInteger _generation;
 pid_t _fallbackPid;
 // Status owners (status.mm in Control Centre and third-party apps): packed widths
 // in tray order, right to left. Control Centre stays rightmost, as on macOS.
 std::vector<pid_t> _statusOrder;
 std::map<pid_t,double> _statusWidths;
 std::map<pid_t,std::string> _statusSent;
 id _statusObserver;
 id _trayObserver;
 id _remoteMenuObserver;
 NSMutableDictionary<NSNumber *,NSArray *> *_traySurfaces;
 NSMutableDictionary<NSNumber *,NSArray *> *_menuSurfaces;
 NSUInteger _fallbackToken;
 nativePresentation::Overview _overview;
}
- (instancetype)initWithRoot:(NSString *)root configuration:(NSDictionary *)configuration {
 if((self=[super init])){
  _root=root;NSMutableDictionary *config=[configuration mutableCopy];
  for(NSString *key in @[@"panelAssets",@"taskAssets"]){
   NSString *path=config[key] ?: ([key isEqual:@"panelAssets"]?@"assets/oxygen-panel":@"assets/oxygen-tasks");
   need([path isKindOfClass:NSString.class] && path.length,"theme asset directory must be a path");
   config[key]=path.isAbsolutePath?path:[root stringByAppendingPathComponent:path];
  }
  _configuration=config;_model=[MAK4DockItems new];_windows=[NSMutableArray new];_coordinatesStatus=YES;
  _traySurfaces=[NSMutableDictionary new];
  _menuSurfaces=[NSMutableDictionary new];
 }
 return self;
}
- (MAK4PanelPreview *)viewIn:(NSPanel *)window{for(NSView *view in window.contentView.subviews)if([view isKindOfClass:MAK4PanelPreview.class])return (MAK4PanelPreview *)view;return nil;}
- (BOOL)overviewActive{return _overview.active();}
- (NSString *)fadeWindows {
 NSMutableString *result=[NSMutableString new];
 for(NSPanel *window in _windows){
  auto target=menuSpaces::target(window);
  [result appendFormat:@"%u %llu\n",(uint32_t)window.windowNumber,(unsigned long long)target.parent];
 }
 return result;
}
- (void)publishFadeWindows {
 if(!self.ownsSessionEndpoint)return;
 CFMessagePortRef registry=CFMessagePortCreateRemote(nullptr,CFSTR("org.mak4.panel.fade"));
 if(!registry)return;
 NSData *data=[[self fadeWindows] dataUsingEncoding:NSUTF8StringEncoding];
 CFMessagePortSendRequest(registry,0,(__bridge CFDataRef)data,.01,0,nullptr,nullptr);
 CFRelease(registry);
}
- (NSString *)status {
 NSMutableString *report=[NSMutableString stringWithFormat:@"PASS: panel host replies; pid=%d space=%llu front=%d overview=%d nativeRevealEvents=%lu\n",getpid(),(unsigned long long)nativePresentation::space(),NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier,_overview.active(),_nativeRevealEvents];
 NSArray<NSRunningApplication *> *nativeDocks=[NSRunningApplication runningApplicationsWithBundleIdentifier:@"com.apple.dock"];
 [report appendFormat:@"  nativeDock=%@ pid=%d replacement=pending\n",nativeDocks.count?@"running":@"stopped",nativeDocks.firstObject.processIdentifier];
 [report appendFormat:@"  nativeFrameEvents=%lu fractionalReveals=%lu\n",_nativeFrameEvents,_nativeFractionalReveals];
 for(NSUInteger i=0;i<_windows.count;++i){
  NSPanel *window=_windows[i];uint32_t display=[_screens[i].deviceDescription[@"NSScreenNumber"] unsignedIntValue];
  [report appendFormat:@"  display=%u space=%llu visible=%d onSpace=%d fullscreen=%d wall=%llu frame=%@\n",display,(unsigned long long)_spaceTargets[i].parent,window.visible,window.onActiveSpace,_spaceTargets[i].fullscreen,(unsigned long long)(_spaceTargets[i].fullscreen?_spaceTargets[i].space:0),NSStringFromRect(window.frame)];
  [report appendFormat:@"    panelHeight=%g nativeMenuHeight=%d docked=%d dockings=%lu watchedApps=%zu windowSnapshots=%lu\n",menuSurface::surface(_configuration,_screens[i]).thickness,nativePresentation::menuBarHeight(display),_docked,_dockings,_moves.watched(),_snapshots];
  NSUInteger trayLayers=0,menuLayers=0;
  for(NSView *child in window.contentView.subviews)if([child isKindOfClass:MAK4RemoteSurfaceView.class]){
   if([child.identifier hasPrefix:@"tray/"])++trayLayers;else if([child.identifier isEqual:@"remote-menu"])++menuLayers;
  }
  [report appendFormat:@"    trayLayers=%lu menuLayers=%lu\n",(unsigned long)trayLayers,(unsigned long)menuLayers];
  // Live task geometry (points, view coordinates) for checking against KDE's rules.
  MAK4PanelPreview *view=[self viewIn:window];
  [report appendFormat:@"    tasks=%@ menuStart=%g statusWidth=%g trayRight=%g",NSStringFromRect(view.tasksFrame),view.menuStart,[self statusTotal],NSMinX(window.frame)+view.trayRight];
  for(NSButton *button in view.taskApplet.taskButtons)
   [report appendFormat:@" [%@ icon=%@]",NSStringFromRect(button.frame),NSStringFromRect([[button valueForKey:@"iconRect"] rectValue])];
  [report appendString:@"\n"];
 }
 return report;
}
- (NSString *)snapshot:(NSString *)directory {
 NSMutableString *written=[NSMutableString new];
 [NSFileManager.defaultManager createDirectoryAtPath:directory withIntermediateDirectories:YES attributes:nil error:nil];
 for(NSUInteger i=0;i<_windows.count;++i){
  NSView *content=_windows[i].contentView;
  NSBitmapImageRep *rep=[content bitmapImageRepForCachingDisplayInRect:content.bounds];if(!rep)continue;
  [content cacheDisplayInRect:content.bounds toBitmapImageRep:rep];
  NSString *path=[directory stringByAppendingPathComponent:[NSString stringWithFormat:@"panel-%lu.png",(unsigned long)i]];
  if([[rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:path atomically:YES])
   [written appendFormat:@"%@ %ldx%ld px for %@\n",path,(long)rep.pixelsWide,(long)rep.pixelsHigh,NSStringFromSize(content.bounds.size)];
 }
 return written;
}
- (MAK4AXMenuView *)fallbackIn:(NSPanel *)window{for(NSView *view in window.contentView.subviews)if([view isKindOfClass:MAK4AXMenuView.class])return (MAK4AXMenuView *)view;return nil;}
// One window per display across the top edge (Plasma geometry from panel.json).
// Level: above Apple's (hidden) bar and its status windows (<= 25), below the
// Global Menu panels (menuLevel) and hosted status items (statusLevel).
- (void)buildWindows {
 if(!_running)return;
 _spaceTopology=nativePresentation::managedDisplays();_nativeReveals.clear();
 auto targets=menuSpaces::targets(_spaceTopology);
 if(targets.empty()){
  if(_windows.count)return; // A transient topology query must not destroy outputs.
  throw std::runtime_error("Native menu-Space topology unavailable");
 }
 NSMutableArray<NSPanel *> *previous=[_windows mutableCopy];
 _windows=[NSMutableArray new];_displays.clear();_presentationKey=nil;
 _spaceTargets=std::move(targets);
 NSMutableArray<NSScreen *> *expanded=[NSMutableArray new];
 for(const auto &target:_spaceTargets)[expanded addObject:target.screen];
 _screens=expanded;
 // Reuse the complete Plasma compositor: shadow tiles extend beyond the panel,
 // and the masked backdrop and solid/translucent frames are composed once.
 for(const auto &target:_spaceTargets){
  NSScreen *screen=target.screen;
  NSPanel *existing=nil;
  for(NSPanel *candidate in previous)if(menuSpaces::target(candidate).key()==target.key()){existing=candidate;break;}
  if(existing){menuSpaces::bind(existing,target);[previous removeObjectIdenticalTo:existing];[_windows addObject:existing];_displays.push_back(screen.frame);continue;}
  menuSurface::Surface surface=menuSurface::surface(_configuration,screen,target.fullscreen);
  NSPanel *window=[[NSPanel alloc] initWithContentRect:surface.window styleMask:NSWindowStyleMaskBorderless|NSWindowStyleMaskNonactivatingPanel backing:NSBackingStoreBuffered defer:NO];
  window.identifier=@"mak4.panel";
  window.releasedWhenClosed=NO;window.hidesOnDeactivate=NO;window.opaque=NO;window.backgroundColor=NSColor.clearColor;window.hasShadow=NO;
  window.level=NSStatusWindowLevel+1;window.ignoresMouseEvents=NO; // = panel-background.hpp backgroundLevel
  window.acceptsMouseMovedEvents=YES;
  menuSpaces::bind(window,target);
  NSView *clip=[[NSView alloc] initWithFrame:NSMakeRect(0,0,NSWidth(surface.window),NSHeight(surface.window))];
  MAK4PanelPreview *view=[[MAK4PanelPreview alloc] initWithRoot:_root model:_model];
  view.drawsChrome=YES;view.frame=clip.bounds;view.accessibilityLabel=@"Oxygen panel";
  view.drawsBackground=NO;
  view.surfaceConfiguration=menuSurface::presentationConfiguration(_configuration,target.fullscreen);
  __weak MAK4PanelHost *weakHost=self;view.trayChanged=^{[weakHost scheduleMeasure];};
  view.autoresizingMask=NSViewNotSizable;
  NSRect body=NSMakeRect(NSMinX(surface.frame)-NSMinX(surface.window),NSMinY(surface.frame)-NSMinY(surface.window),NSWidth(surface.frame),NSHeight(surface.frame));
  MAK4AXMenuView *fallback=[[MAK4AXMenuView alloc] initWithFrame:body];
  fallback.font=[NSFont menuBarFontOfSize:std::clamp([_configuration[@"fontSize"] ?: @14 doubleValue],8.0,32.0)];
  fallback.foreground=menuSurface::color(_configuration[@"text"],NSColor.whiteColor);
  fallback.panelAssets=_configuration[@"panelAssets"];
  fallback.highlightedText=appletHover::foreground(fallback.foreground);
  fallback.contentLeft=surface.geometry.content.left-surface.geometry.frame.x;
  if(_fallbackPid>0)[fallback showApplication:_fallbackPid screen:screen.frame];
  [clip addSubview:view];[clip addSubview:fallback];window.contentView=clip;[view start];
  [_windows addObject:window];_displays.push_back(screen.frame);
 }
 for(NSPanel *window in previous){[[self fallbackIn:window] clear];[[self viewIn:window] stop];window.identifier=nil;[window orderOut:nil];[window close];}
 _background.update(_configuration,NSIndexSet.indexSet,NSStatusWindowLevel,&_spaceTargets,_windows);
 [self publishFadeWindows];
 [self scheduleFrameRefresh];[self scheduleMeasure];
}
- (void)measure {
 _measurePending=NO;
 if(!_running || _overview.active())return;
 auto wanted=menuSpaces::targets(_spaceTopology);
 if(!wanted.empty() && menuSpaces::signature(wanted)!=menuSpaces::signature(_spaceTargets))[self buildWindows];
 // Before any window below moves: see Background::coverage.
 if(_coverageDirty){_coverageDirty=NO;++_snapshots;_coverage=menuSurface::Background::coverage(_configuration);[self updateTouching:_coverage];}
 NSArray *coverage=_coverage;
 menuSurface::floatingness=_floatingAnimation.value(CACurrentMediaTime());
 [self scheduleFloatingFrame];
 pid_t front=NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier;
 auto found=_menuEnds.find(front);bool announced=found!=_menuEnds.end();
 [self updateFallback:announced?0:front];
 NSMutableString *key=[NSMutableString new];
 for(NSScreen *screen in _screens)[key appendFormat:@"%@/%d;",screen.deviceDescription[@"NSScreenNumber"],nativePresentation::fullscreen([screen.deviceDescription[@"NSScreenNumber"] unsignedIntValue])];
 [key appendFormat:@"gap=%d",int(std::round(kdePanel::floatingGap*menuSurface::floatingness))];
 if(![_presentationKey isEqual:key]){
  _presentationKey=[key copy];_background.update(_configuration,NSIndexSet.indexSet,NSStatusWindowLevel,&_spaceTargets,_windows);
 }
 for(NSUInteger i=0;i<_windows.count;++i){
  NSPanel *window=_windows[i];
  const auto &target=_spaceTargets[i];
  bool fullscreen=target.fullscreen,activeSpace=menuSpaces::current(target,_spaceTopology);
  uint64_t wall=fullscreen?target.space:0;
  auto state=_nativeReveals.find(wall);
  double nativeReveal=state!=_nativeReveals.end()?state->second:nativePresentation::spaceReveal(wall,nativePresentation::visible()?1:0);
  auto ownerReveal=_ownerReveals.find({front,nativePresentation::space()});
  if(announced && ownerReveal!=_ownerReveals.end())nativeReveal=ownerReveal->second;
  // Desktop persistence is independent of native menu-bar autohide and whether
  // the foreground application accepts an injected menu runtime.
  double reveal=fullscreen?(activeSpace?nativeReveal:0):1;
  menuSurface::Surface surface=menuSurface::surface(_configuration,_screens[i],target.fullscreen);
  MAK4PanelPreview *view=[self viewIn:window];
  view.surfaceConfiguration=menuSurface::presentationConfiguration(_configuration,target.fullscreen);
  NSRect body=NSMakeRect(NSMinX(surface.frame)-NSMinX(surface.window),NSMinY(surface.frame)-NSMinY(surface.window),NSWidth(surface.frame),NSHeight(surface.frame));
  auto savedFront=_fronts.find(target.key());
  pid_t menuOwner=activeSpace?front:(savedFront!=_fronts.end()?savedFront->second:0);
  auto savedEnd=_menuEnds.find(menuOwner);
  view.menuEnd=(savedEnd!=_menuEnds.end()?savedEnd->second:[self fallbackIn:window].menuEnd)+body.origin.x;
  NSRect frame=_background.baseFrames[i];
  NSPoint contentOrigin=NSMakePoint(NSMinX(surface.window)-NSMinX(frame),NSMinY(surface.window)-NSMinY(frame));
  frame.origin.y+=menuReveal::travel(reveal,surface.thickness); // native whole-point body travel; excludes floating margins
  if(!NSEqualRects(window.frame,frame))[window setFrame:frame display:NO];
  view.frame=NSMakeRect(contentOrigin.x,contentOrigin.y,NSWidth(surface.window),NSHeight(surface.window));
  if(reveal<=0){if(window.visible)[window orderOut:nil];}
  else if(!window.visible)[window orderFrontRegardless];
  view.statusWidth=target.display==_spaceTargets.front().display?[self statusTotal]:0;
  [view layoutSubtreeIfNeeded];
  [self layoutRemoteTray:window surface:surface origin:contentOrigin];
  [self layoutRemoteMenu:window owner:menuOwner surface:surface origin:contentOrigin];
  MAK4AXMenuView *fallback=[self fallbackIn:window];
  NSRect fallbackFrame=body;fallbackFrame.origin.x=view.menuStart-fallback.contentLeft;
  fallbackFrame.size.width=std::max(0.0,(double)NSMaxX(body)-fallbackFrame.origin.x);
  fallbackFrame.origin.x+=contentOrigin.x;fallbackFrame.origin.y+=contentOrigin.y;
  if(!NSEqualRects(fallback.frame,fallbackFrame))fallback.frame=fallbackFrame;
  if(announced && activeSpace){
   // Titles keep their own local metrics; move the entire native menu surface
   // after the allocated task slot, including its popup anchors and AX frames.
   double inset=NSMinX(surface.content)-NSMinX(surface.frame);
   double offset=view.menuStart-body.origin.x-inset;
   NSString *placement=[NSString stringWithFormat:@"%d %u %.2f %d %d %.6f",front,[_screens[i].deviceDescription[@"NSScreenNumber"] unsignedIntValue],std::max(0.0,offset),_overview.active()?1:0,_docked?1:0,menuSurface::floatingness];
   [NSDistributedNotificationCenter.defaultCenter postNotificationName:@"org.mak4.panel.menu-layout" object:placement userInfo:nil deliverImmediately:YES];
  }
  // The front app of this Space, when it is not the active one, keeps its menu here too and
  // needs the same placement (sent only when it changes).
  auto owner=_fronts.find(target.key());
  if(owner!=_fronts.end() && owner->second>0 && !(announced && activeSpace && owner->second==front)){
   double inset=NSMinX(surface.content)-NSMinX(surface.frame);
   double offset=view.menuStart-body.origin.x-inset;
   NSString *placement=[NSString stringWithFormat:@"%d %u %.2f %d %d %.6f",owner->second,[_screens[i].deviceDescription[@"NSScreenNumber"] unsignedIntValue],std::max(0.0,offset),_overview.active()?1:0,_docked?1:0,menuSurface::floatingness];
   if(_placementSent[owner->second]!=placement.UTF8String){
    _placementSent[owner->second]=placement.UTF8String;
    [NSDistributedNotificationCenter.defaultCenter postNotificationName:@"org.mak4.panel.menu-layout" object:placement userInfo:nil deliverImmediately:YES];
   }
  }
 }
 _background.applyAppearance(_configuration,coverage);
 [self postStatusLayout];
}
// Panel.qml:86-123 and 191: a floating panel is "covered" while an ordinary visible window of
// the current desktop intersects the panel window moved 1 px in from its edge
// (dogdeGeometryByDistance(+1)); the raw answer is debounced by 10 ms. Covered, it docks
// (floatPanel false, Panel.qml:196-214) and every surface takes the attached layout
// (menuSurface::docked). The region is always the floating window, so docking cannot undock
// itself. WindowServer reserves only the thickness (Plasma's exclusive zone), so a window can
// reach the floating gap, which docks the panel; nothing ever sits behind it.
- (void)updateTouching:(NSArray *)coverage {
 bool touching=false;
 if([_configuration[@"integrated"] boolValue] && [_configuration[@"floating"] boolValue]){
  NSArray *list=coverage ?: menuSurface::coverageWindows();
  for(const auto &target:_spaceTargets){
   if(target.fullscreen || !target.screen || !menuSpaces::current(target,_spaceTopology))continue;
   NSRect screen=target.screen.frame;
   auto floating=menuSurface::surface(_configuration,screen,menuSurface::fixedMargins(_configuration));
   NSRect region=menuSurface::dodgeRegion(floating.window,screen,menuSurface::location(_configuration),1);
   touching=touching || menuSurface::windowCovers(list,region,menuSurface::primaryHeight());
  }
 }
 if(touching==_docked){_touchSettled=NO;return;}
 if(!_touchSettled){
  if(_touchWaiting)return;
  _touchWaiting=YES;
  __weak MAK4PanelHost *weak=self;
  dispatch_after(dispatch_time(DISPATCH_TIME_NOW,10*NSEC_PER_MSEC),dispatch_get_main_queue(),^{
   MAK4PanelHost *owner=weak;if(!owner)return;
   owner->_touchWaiting=NO;owner->_touchSettled=YES;[owner scheduleMeasure];
  });
  return;
 }
 _touchSettled=NO;_docked=touching;menuSurface::docked=touching;++_dockings;
 _floatingAnimation.retarget(touching,CACurrentMediaTime());
}
- (void)scheduleFloatingFrame {
 if(_floatingFramePending || !_floatingAnimation.active(CACurrentMediaTime()))return;
 _floatingFramePending=YES;
 NSUInteger generation=_generation;
 __weak MAK4PanelHost *weak=self;
 dispatch_after(dispatch_time(DISPATCH_TIME_NOW,NSEC_PER_SEC/120),dispatch_get_main_queue(),^{
  MAK4PanelHost *owner=weak;if(!owner)return;
  owner->_floatingFramePending=NO;
  if(owner->_running && owner->_generation==generation)[owner measure];
 });
}
// The frontmost app becomes the front of every current Space (one per display).
- (void)recordFront {
 pid_t pid=NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier;
 if(pid<=0)return;
 for(const auto &target:menuSpaces::targets(_spaceTopology))
  if(menuSpaces::current(target,_spaceTopology))_fronts[target.key()]=pid;
 [self postFronts];
}
// Spaces not visited since the host started: the owner of each Space's topmost ordinary
// window, which is the app WindowServer makes active when the Space is entered.
- (void)seedFronts {
 using Spaces=CFArrayRef(*)(uint32_t,uint32_t,CFArrayRef);using Connection=uint32_t(*)();
 static Spaces spacesFor=(Spaces)dlsym(RTLD_DEFAULT,"SLSCopySpacesForWindows");
 static Connection connection=(Connection)dlsym(RTLD_DEFAULT,"SLSMainConnectionID");
 auto targets=menuSpaces::targets(_spaceTopology);
 if(spacesFor && connection && nativePresentation::matchingSkyLight((void *)spacesFor)){
  NSArray *windows=CFBridgingRelease(CGWindowListCopyWindowInfo(kCGWindowListOptionAll|kCGWindowListExcludeDesktopElements,kCGNullWindowID));
  for(NSDictionary *info in windows){ // front to back
   if([info[(id)kCGWindowLayer] intValue]!=0 || [info[(id)kCGWindowAlpha] doubleValue]<=0)continue;
   pid_t pid=[info[(id)kCGWindowOwnerPID] intValue];
   if([NSRunningApplication runningApplicationWithProcessIdentifier:pid].activationPolicy!=NSApplicationActivationPolicyRegular)continue;
   NSArray *ids=@[info[(id)kCGWindowNumber]];
   NSArray *spaces=CFBridgingRelease(spacesFor(connection(),7,(__bridge CFArrayRef)ids));
   for(NSNumber *space in spaces)for(const auto &target:targets)
    if(target.space==space.unsignedLongLongValue && !_fronts.count(target.key()))_fronts[target.key()]=pid;
  }
 }
 [self recordFront];
}
// "KEY=PID ..." to every Global Menu runtime: each keeps its menu on the Spaces it fronts, so a
// Space already shows its menu while it slides in (as WindowServer's per-Space menu bars do).
- (void)postFronts {
 NSMutableArray *parts=[NSMutableArray new];
 for(auto &[key,pid]:_fronts)[parts addObject:[NSString stringWithFormat:@"%s=%d",key.c_str(),pid]];
 NSString *message=[parts componentsJoinedByString:@" "];
 if([message isEqual:_frontsSent])return;
 _frontsSent=message;
 [NSDistributedNotificationCenter.defaultCenter postNotificationName:@"org.mak4.panel.fronts" object:message userInfo:nil deliverImmediately:YES];
}
- (double)statusTotal{double total=0;for(auto &entry:_statusWidths)total+=entry.second;return total;}
- (void)remoteChanged:(NSString *)message kind:(NSString *)kind {
 NSDictionary *data=remoteSurface::decode(message);
 if(![data isKindOfClass:NSDictionary.class] || ![data[@"pid"] isKindOfClass:NSNumber.class] ||
    ![data[@"surfaces"] isKindOfClass:NSArray.class])return;
 pid_t pid=[data[@"pid"] intValue];if(pid<=0)return;
 if([kind isEqual:@"tray"]){if(self.coordinatesStatus)_traySurfaces[@(pid)]=data[@"surfaces"];}
 else if([kind isEqual:@"menu"]){
  if(![data[@"end"] isKindOfClass:NSNumber.class])return;
  if([data[@"end"] doubleValue]<0){[_menuSurfaces removeObjectForKey:@(pid)];_menuEnds.erase(pid);}
  else{_menuSurfaces[@(pid)]=data[@"surfaces"];_menuEnds[pid]=[data[@"end"] doubleValue];}
 }else return;
 [self scheduleMeasure];
}
- (void)layoutRemoteMenu:(NSPanel *)window owner:(pid_t)pid surface:(menuSurface::Surface)surface origin:(NSPoint)origin {
 auto target=menuSpaces::target(window);
 NSDictionary *selected=nil;
 for(NSDictionary *item in _menuSurfaces[@(pid)])if([item[@"target"] isEqual:@(target.key().c_str())]){selected=item;break;}
 MAK4RemoteSurfaceView *remote=nil;
 for(NSView *candidate in window.contentView.subviews)if([candidate.identifier isEqual:@"remote-menu"]){remote=(MAK4RemoteSurfaceView *)candidate;break;}
 [self fallbackIn:window].hidden=selected!=nil;
 if(!selected){[remote removeFromSuperview];return;}
 if(!remote){remote=[MAK4RemoteSurfaceView new];remote.identifier=@"remote-menu";remote.runtime=@"menubar-bar";[window.contentView addSubview:remote];}
 remote.owner=pid;remote.sourceWindow=[selected[@"window"] integerValue];
 MAK4PanelPreview *view=[self viewIn:window];
 remote.frame=NSMakeRect(origin.x+view.menuStart-[selected[@"inset"] doubleValue],
     origin.y+NSMinY(surface.frame)-NSMinY(surface.window),[selected[@"width"] doubleValue],[selected[@"height"] doubleValue]);
 remote.hidden=!view.contentFits;
 remote.contextId=[selected[@"context"] unsignedIntValue];
}
- (void)layoutRemoteTray:(NSPanel *)window surface:(menuSurface::Surface)surface origin:(NSPoint)origin {
 NSMutableSet<NSString *> *wanted=[NSMutableSet new];
 MAK4PanelPreview *view=[self viewIn:window];
 double right=origin.x+view.trayRight;
 double bottom=origin.y+NSMinY(surface.frame)-NSMinY(surface.window);
 auto target=menuSpaces::target(window);
 if(!_spaceTargets.empty() && target.display==_spaceTargets.front().display && view.contentFits)
 for(pid_t pid:_statusOrder){
  for(NSDictionary *item in _traySurfaces[@(pid)]){
   NSString *key=[NSString stringWithFormat:@"tray/%d/%@",pid,item[@"window"]];[wanted addObject:key];
   MAK4RemoteSurfaceView *remote=nil;
   for(NSView *candidate in window.contentView.subviews)
    if([candidate.identifier isEqual:key]){remote=(MAK4RemoteSurfaceView *)candidate;break;}
   if(!remote){remote=[MAK4RemoteSurfaceView new];remote.identifier=key;remote.owner=pid;remote.runtime=@"menubar-status";remote.sourceWindow=[item[@"window"] integerValue];[window.contentView addSubview:remote];}
   remote.frame=NSMakeRect(right+[item[@"x"] doubleValue],bottom+[item[@"y"] doubleValue],[item[@"width"] doubleValue],[item[@"height"] doubleValue]);
   remote.contextId=[item[@"context"] unsignedIntValue];
  }
  right-=_statusWidths[pid];
 }
 for(NSView *candidate in [window.contentView.subviews copy])
  if([candidate.identifier hasPrefix:@"tray/"] && ![wanted containsObject:candidate.identifier])[candidate removeFromSuperview];
}
// The tray lives on the first display's panel. Each owner receives the right edge
// of its items; nothing is re-sent unless it changed.
- (void)postStatusLayout {
 if(!self.coordinatesStatus)return;
 NSPanel *window=nil;
 for(NSPanel *candidate in _windows)if(menuSpaces::current(menuSpaces::target(candidate),_spaceTopology)){window=candidate;break;}
 if(!window)return;
 MAK4PanelPreview *view=[self viewIn:window];
 auto target=menuSpaces::target(window);
 auto surface=menuSurface::surface(_configuration,target.screen,target.fullscreen);
 NSPoint contentOrigin=[window convertPointToScreen:[view convertPoint:NSZeroPoint toView:nil]];
 double bodyY=contentOrigin.y+NSMinY(surface.frame)-NSMinY(surface.window);
 double right=contentOrigin.x+view.trayRight;
 bool visible=window.visible && view.contentFits;
 for(pid_t pid:_statusOrder){
  char message[160];snprintf(message,sizeof message,"%d %.2f %.2f %.2f %d %llu %d",pid,right,bodyY,(double)surface.thickness,visible?1:0,(unsigned long long)target.parent,_overview.active()?1:0);
  right-=_statusWidths[pid];
  if(_statusSent[pid]==message)continue;_statusSent[pid]=message;
  [NSDistributedNotificationCenter.defaultCenter postNotificationName:@"org.mak4.panel.status-layout" object:@(message) userInfo:nil deliverImmediately:YES];
 }
}
- (void)statusChanged:(NSString *)object {
 NSArray<NSString *> *parts=[object componentsSeparatedByString:@" "];if(parts.count!=2)return;
 pid_t pid=(pid_t)parts[0].intValue;double width=parts[1].doubleValue;if(pid<=0 || !std::isfinite(width))return;
 auto known=std::find(_statusOrder.begin(),_statusOrder.end(),pid);
 if(width<0){if(known!=_statusOrder.end())_statusOrder.erase(known);_statusWidths.erase(pid);_statusSent.erase(pid);[_traySurfaces removeObjectForKey:@(pid)];}
 else {
  if(known==_statusOrder.end()){
   bool controlCentre=[[NSRunningApplication runningApplicationWithProcessIdentifier:pid].bundleIdentifier isEqual:@"com.apple.controlcenter"];
   if(controlCentre)_statusOrder.insert(_statusOrder.begin(),pid);else _statusOrder.push_back(pid);
  }
  _statusWidths[pid]=width;_statusSent.erase(pid);
 }
 [self scheduleMeasure];
}
// A runtime announces on activation within milliseconds; only an app that stays
// silent for this grace period gets the AX fallback (no flash for injected apps).
- (void)updateFallback:(pid_t)pid {
 if(pid==_fallbackPid)return;
 _fallbackPid=pid;NSUInteger token=++_fallbackToken;
 for(NSPanel *window in _windows)[[self fallbackIn:window] clear];
 if(!pid || pid==getpid())return;
 __weak MAK4PanelHost *weak=self;
 dispatch_after(dispatch_time(DISPATCH_TIME_NOW,(int64_t)(0.2*NSEC_PER_SEC)),dispatch_get_main_queue(),^{
  MAK4PanelHost *owner=weak;if(!owner || owner->_fallbackToken!=token || owner->_menuEnds.count(pid))return;
  for(NSPanel *window in owner->_windows)[[owner fallbackIn:window] showApplication:pid screen:(window.screen ?: NSScreen.mainScreen).frame];
  [owner scheduleMeasure];
 });
}
// After an event that can move, show or hide windows: re-reads them.
- (void)scheduleMeasure {_coverageDirty=YES;[self scheduleRevealMeasure];}
// Reveal progress only: panel positions move, the windows under them do not.
- (void)scheduleRevealMeasure {
 if(_measurePending)return;_measurePending=YES;
 __weak MAK4PanelHost *weak=self;
 CFRunLoopPerformBlock(CFRunLoopGetMain(),kCFRunLoopCommonModes,^{[weak measure];});CFRunLoopWakeUp(CFRunLoopGetMain());
}
- (void)scheduleFrameRefresh {
 if(_frameRefreshPending)return;_frameRefreshPending=YES;
 __weak MAK4PanelHost *weak=self;
 CFRunLoopPerformBlock(CFRunLoopGetMain(),kCFRunLoopCommonModes,^{
  MAK4PanelHost *owner=weak;if(!owner)return;owner->_frameRefreshPending=NO;
  if(owner->_running){owner->_spaceTopology=nativePresentation::managedDisplays();owner->_nativeFrames.refresh();[owner scheduleMeasure];}
 });CFRunLoopWakeUp(CFRunLoopGetMain());
}
- (void)menuChanged:(NSString *)object {
 NSArray<NSString *> *parts=[object componentsSeparatedByString:@" "];if(parts.count<2 || parts.count>4)return;
 pid_t pid=(pid_t)parts[0].intValue;double end=parts[1].doubleValue,reveal=parts.count>=3?parts[2].doubleValue:1;
 uint64_t space=parts.count==4?strtoull(parts[3].UTF8String,nullptr,10):0;
 if(pid<=0 || !std::isfinite(end) || !std::isfinite(reveal))return;
 if(end<0){_menuEnds.erase(pid);for(auto i=_ownerReveals.begin();i!=_ownerReveals.end();)if(i->first.first==pid)i=_ownerReveals.erase(i);else ++i;}
 else{if(!_menuEnds.count(pid)){_frontsSent=nil;_placementSent.erase(pid);[self postFronts];}_menuEnds[pid]=end;if(space)_ownerReveals[{pid,space}]=std::clamp(reveal,0.0,1.0);}
 if(pid==NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier)[self scheduleRevealMeasure];
}
- (void)start {
 _running=YES;
 __weak MAK4PanelHost *weak=self;
 _nativeVisibility.start(^(bool visible){
  MAK4PanelHost *owner=weak;if(!owner || !owner->_running)return;
  ++owner->_nativeRevealEvents;owner->_spaceTopology=nativePresentation::managedDisplays();
  // Seed the current native amount rather than jumping to an endpoint. Window
  // movement events supply subsequent progress for uninjected applications.
  for(NSScreen *screen in owner->_screens){
   uint32_t display=[screen.deviceDescription[@"NSScreenNumber"] unsignedIntValue];
   if([nativePresentation::displaySpace(owner->_spaceTopology,display)[@"id64"] unsignedLongLongValue]!=nativePresentation::space())continue;
   uint64_t wall=nativePresentation::wallSpace(owner->_spaceTopology,display);
   if(wall)owner->_nativeReveals[wall]=nativePresentation::spaceReveal(wall,visible?1:0);
  }
  [owner measure];
 });
 _overview.start(^(bool active){
  MAK4PanelHost *owner=weak;if(!owner)return;
  if(active)for(NSPanel *window in owner->_windows)[[owner fallbackIn:window] cancelMenu];
  [NSDistributedNotificationCenter.defaultCenter postNotificationName:@"org.mak4.panel.overview" object:active?@"1":@"0" userInfo:nil deliverImmediately:YES];
  owner->_coverageDirty=YES;[owner measure];
 });
 if(self.coordinatesStatus)_statusObserver=[NSDistributedNotificationCenter.defaultCenter addObserverForName:@"org.mak4.panel.status" object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *note){
  if([note.object isKindOfClass:NSString.class])[weak statusChanged:note.object];
 }];
 if(self.coordinatesStatus)_trayObserver=[NSDistributedNotificationCenter.defaultCenter addObserverForName:@"org.mak4.panel.tray-surfaces" object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *note){
  [weak remoteChanged:note.object kind:@"tray"];
 }];
 _remoteMenuObserver=[NSDistributedNotificationCenter.defaultCenter addObserverForName:@"org.mak4.panel.menu-surfaces" object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *note){
  [weak remoteChanged:note.object kind:@"menu"];
 }];
 _menuObserver=[NSDistributedNotificationCenter.defaultCenter addObserverForName:menuNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *note){
  if([note.object isKindOfClass:NSString.class])[weak menuChanged:note.object];
 }];
 _workspaceObservers=[NSMutableArray new];NSNotificationCenter *workspace=NSWorkspace.sharedWorkspace.notificationCenter;
 for(NSString *name in @[NSWorkspaceDidActivateApplicationNotification,NSWorkspaceDidHideApplicationNotification,NSWorkspaceDidUnhideApplicationNotification])
  [_workspaceObservers addObject:[workspace addObserverForName:name object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *){MAK4PanelHost *owner=weak;if(owner){owner->_spaceTopology=nativePresentation::managedDisplays();[owner recordFront];}[weak scheduleFrameRefresh];[weak scheduleMeasure];}]];
 [_workspaceObservers addObject:[workspace addObserverForName:NSWorkspaceActiveSpaceDidChangeNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *){
  MAK4PanelHost *owner=weak;if(!owner)return;
  // Never reuse the reveal left by a previous visit to a fullscreen Space.
  // Seed directly from AppKit, then let the foreground owner's native callback
  // supply fractional reveal updates. Native window events cover other owners.
  owner->_spaceTopology=nativePresentation::managedDisplays();owner->_nativeReveals.clear();owner->_ownerReveals.clear();owner->_coverageDirty=YES;[owner recordFront];[owner measure];
  [owner scheduleFrameRefresh];
  for(NSPanel *window in owner->_windows)[[owner fallbackIn:window] cancelMenu];
  [NSDistributedNotificationCenter.defaultCenter postNotificationName:@"org.mak4.panel.menu-request" object:nil userInfo:nil deliverImmediately:YES];
 }]];
 [_workspaceObservers addObject:[workspace addObserverForName:NSWorkspaceDidLaunchApplicationNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *note){
  MAK4PanelHost *owner=weak;if(owner){owner->_overview.refresh();owner->_moves.watch(note.userInfo[NSWorkspaceApplicationKey]);}
  [weak scheduleMeasure];
 }]];
 [_workspaceObservers addObject:[workspace addObserverForName:NSWorkspaceDidTerminateApplicationNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *note){
  MAK4PanelHost *owner=weak;if(!owner)return;
  pid_t gone=[note.userInfo[NSWorkspaceApplicationKey] processIdentifier];owner->_moves.forget(gone);for(auto i=owner->_fronts.begin();i!=owner->_fronts.end();)if(i->second==gone)i=owner->_fronts.erase(i);else ++i;owner->_placementSent.erase(gone);[owner postFronts];[owner menuChanged:[NSString stringWithFormat:@"%d -1",gone]];
  [owner statusChanged:[NSString stringWithFormat:@"%d -1",gone]];[owner scheduleMeasure];
 }]];
 _moves.start(^{[weak scheduleMeasure];});
 [self seedFronts];
 _observers=[NSMutableArray new];
 [_observers addObject:[NSNotificationCenter.defaultCenter addObserverForName:NSApplicationDidChangeScreenParametersNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *){[weak buildWindows];}]];
 [self buildWindows];
 _nativeFrames.start(^(uint32_t type,uint32_t window){
  MAK4PanelHost *owner=weak;if(!owner || !owner->_running)return;
  if(type==0x32b){[owner scheduleFrameRefresh];return;}
  // Keep the existing injected-owner path. This listener supplies progress
  // only to apps such as T3 that have no injected menu owner.
  pid_t front=NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier;
  if(owner->_menuEnds.count(front) || owner->_overview.active())return;
  NSDictionary *entry=owner->_nativeFrames.visibleWindow(window);if(!entry)return;
  CGRect bounds;
  if(!CGRectMakeWithDictionaryRepresentation((__bridge CFDictionaryRef)entry[(id)kCGWindowBounds],&bounds))return;
  bool changed=false;
  for(NSScreen *screen in owner->_screens){
   uint32_t display=[screen.deviceDescription[@"NSScreenNumber"] unsignedIntValue];
   if(!CGRectIntersectsRect(bounds,CGDisplayBounds(display)) || !nativePresentation::fullscreen(display))continue;
   uint64_t wall=nativePresentation::wallSpace(owner->_spaceTopology,display);
   double amount=nativePresentation::spaceReveal(wall,-1);if(amount<0)return;
   ++owner->_nativeFrameEvents;
   if(amount>0 && amount<1)++owner->_nativeFractionalReveals;
   auto old=owner->_nativeReveals.find(wall);
   if(old==owner->_nativeReveals.end() || old->second!=amount){owner->_nativeReveals[wall]=amount;changed=true;}
  }
  if(changed)[owner measure];
 });
 // Owners that started before this host announce their widths again.
 if(self.coordinatesStatus)[NSDistributedNotificationCenter.defaultCenter postNotificationName:@"org.mak4.panel.status-request" object:nil userInfo:nil deliverImmediately:YES];
 [NSDistributedNotificationCenter.defaultCenter postNotificationName:@"org.mak4.panel.menu-request" object:nil userInfo:nil deliverImmediately:YES];
}
- (void)stop {
 _running=NO;
 _moves.stop();_docked=NO;menuSurface::docked=false;_touchSettled=NO;
 _floatingAnimation={};menuSurface::floatingness=1;
 _fronts.clear();_frontsSent=nil;_placementSent.clear();
 _nativeVisibility.stop();
 _nativeFrames.stop();_frameRefreshPending=NO;
 ++_generation;
 _overview.stop();
 [NSDistributedNotificationCenter.defaultCenter postNotificationName:@"org.mak4.panel.overview" object:@"0" userInfo:nil deliverImmediately:YES];
 if(_statusObserver)[NSDistributedNotificationCenter.defaultCenter removeObserver:_statusObserver];_statusObserver=nil;
 if(_trayObserver)[NSDistributedNotificationCenter.defaultCenter removeObserver:_trayObserver];_trayObserver=nil;
 [_traySurfaces removeAllObjects];
 if(_remoteMenuObserver)[NSDistributedNotificationCenter.defaultCenter removeObserver:_remoteMenuObserver];_remoteMenuObserver=nil;
 [_menuSurfaces removeAllObjects];
 if(_menuObserver)[NSDistributedNotificationCenter.defaultCenter removeObserver:_menuObserver];_menuObserver=nil;
 for(id observer in _workspaceObservers)[NSWorkspace.sharedWorkspace.notificationCenter removeObserver:observer];_workspaceObservers=nil;
 for(id observer in _observers)[NSNotificationCenter.defaultCenter removeObserver:observer];_observers=nil;
 for(NSPanel *window in _windows){MAK4AXMenuView *fallback=[self fallbackIn:window];[fallback clear];[fallback finishMenuWork];[[self viewIn:window] stop];[window orderOut:nil];[window close];}
 [_windows removeAllObjects];
 [self publishFadeWindows];
 _background.clear();
}
@end

static NSDictionary *panelConfiguration(NSString *root){
 NSString *path=@(getenv("MAK4_MENU_CONFIG") ?: "config/panel.json");
 if(!path.isAbsolutePath)path=[root stringByAppendingPathComponent:path];
 NSData *data=[NSData dataWithContentsOfFile:path];
 id parsed=data?[NSJSONSerialization JSONObjectWithData:data options:0 error:nil]:nil;
 need([parsed isKindOfClass:NSDictionary.class],"config/panel.json is missing or invalid");
 auto error=menuSurface::validate(parsed);need(error.empty(),error);
 return parsed;
}

static CFStringRef const hostPortName=CFSTR("org.mak4.panel.host");
static CFDataRef hostStatusReply(CFMessagePortRef,SInt32 message,CFDataRef request,void *context){
 MAK4PanelHost *host=(__bridge MAK4PanelHost *)context;NSString *text=nil;
 if(message==1)text=[host status];
 if(message==3)text=[host fadeWindows];
 if(message==4 && request){
  NSDictionary *data=remoteSurface::decode([[NSString alloc] initWithData:(__bridge NSData *)request encoding:NSUTF8StringEncoding]);
  if([data isKindOfClass:NSDictionary.class])[host remoteChanged:data[@"message"] kind:data[@"kind"]];
  return nullptr;
 }
 // 2: render each panel window's own content to DIRECTORY/panel-N.png (this process's
 // views only, no screen capture) and reply with the written paths.
 else if(message==2 && request)text=[host snapshot:[[NSString alloc] initWithData:(__bridge NSData *)request encoding:NSUTF8StringEncoding]];
 if(!text)return nullptr;
 NSData *data=[text dataUsingEncoding:NSUTF8StringEncoding];
 return CFDataCreate(nullptr,(const UInt8 *)data.bytes,data.length);
}
int panelHostStatus(int message,NSString *argument){
 CFMessagePortRef remote=CFMessagePortCreateRemote(nullptr,hostPortName);
 NSData *payload=[argument dataUsingEncoding:NSUTF8StringEncoding];
 if(!remote){fputs("ERROR: panel host endpoint unavailable; restart with mak4 panel on.\n",stderr);return 1;}
 CFDataRef reply=nullptr;
 SInt32 result=CFMessagePortSendRequest(remote,message,(__bridge CFDataRef)payload,1,5,kCFRunLoopDefaultMode,&reply);CFRelease(remote);
 if(result!=kCFMessagePortSuccess || !reply){if(reply)CFRelease(reply);fputs("ERROR: panel host is not responding.\n",stderr);return 1;}
 fwrite(CFDataGetBytePtr(reply),1,CFDataGetLength(reply),stdout);CFRelease(reply);return 0;
}
int runIntegratedPanel(NSString *root,double duration,int thickness){
 [NSApplication sharedApplication];[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited]; // never takes launch activation; panels still get first mouse
 NSDictionary *configuration=panelConfiguration(root);
 if(thickness){NSMutableDictionary *override=[configuration mutableCopy];override[@"thickness"]=@(thickness);configuration=override;}
 need(NSScreen.screens.count,"No display available");
 auto config=menuSurface::panelConfig(configuration);
 need(config.location==kdePanel::Location::Top && config.length==kdePanel::Length::Fill,"The replacement panel uses the full-width top edge");
 MAK4PanelHost *host=[[MAK4PanelHost alloc] initWithRoot:root configuration:configuration];
 CFMessagePortContext context{0,(__bridge void *)host,nullptr,nullptr,nullptr};
 CFMessagePortRef port=CFMessagePortCreateLocal(nullptr,hostPortName,hostStatusReply,&context,nullptr);
 need(port,"Another panel host already owns the session endpoint");
 host.ownsSessionEndpoint=YES;
 CFRunLoopSourceRef source=CFMessagePortCreateRunLoopSource(nullptr,port,0);
 CFRunLoopAddSource(CFRunLoopGetMain(),source,kCFRunLoopCommonModes);
 [host start];
 fprintf(stderr,"Oxygen integrated panel, build %s %s, %d pt body, %s desktop / attached fullscreen.\nStop with Ctrl-C (or SIGTERM).\n",__DATE__,__TIME__,config.thickness,config.floating?"floating":"attached");
 runUntilStopped(duration);
 [host stop];CFMessagePortInvalidate(port);CFRunLoopRemoveSource(CFRunLoopGetMain(),source,kCFRunLoopCommonModes);CFRelease(source);CFRelease(port);menuPanel::clear();return 0;
}
