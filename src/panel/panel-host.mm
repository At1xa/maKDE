// One KDE/Oxygen composition per native menu Space. Menu and tray owners supply
// local rendering contexts; this host owns geometry, animation and hit placement
// for the complete panel. Source processes receive screen anchors on demand.
#import "preview.hpp"
#include "ready.h"
// MAK4_TIMING=1: milliseconds since the host's main at each start-up milestone.
static double hostStarted;
static void milestone(const char *name){
 if(!getenv("MAK4_TIMING") || !*getenv("MAK4_TIMING"))return;
 fprintf(stderr,"panel host %6.1f ms %s\n",(NSProcessInfo.processInfo.systemUptime-hostStarted)*1000,name);
}
#include "status-record.h"
#include "status-launch.h"
#include "tray-layout.h"
#include "fade-sources.h"
#include "source-layout.h"
#include "composition-cache.h"
#include "source-layout-state.h"
#include "update-schedule.h"
#include "retired-keys.h"
#include "owner-watch.h"
#include "docking.h"
#include "space-state.h"
#include "dock-session.h"
#include "minimize-targets.h"
#include "../menubar/menu-notice.h"
#include "../menubar/menu-signal.h"
#include <atomic>
#import <ApplicationServices/ApplicationServices.h>
#include "menu-query.h"
#import <QuartzCore/QuartzCore.h>
#include "../menubar/surface-config.hpp"
#include "../menubar/panel-image.hpp"
#include "../menubar/panel-background.hpp"
#include "../menubar/native-presentation.hpp"
#include "../menubar/native-overview.hpp"
#include "../menubar/native-visibility.hpp"
#include "../menubar/native-status-items.hpp"
#include "../menubar/status-pixels.h"
#include "../menubar/status-transport.h"
#include <libproc.h>
#include <notify.h>
#include <sys/sysctl.h>
#include "applet-hover.hpp"
#include "../menubar/native-menu-frames.hpp"
#include "../menubar/reveal-state.hpp"
#include "window-moves.hpp"
#include "remote-view.hpp"
#include "../dock/frame.hpp"
#include "../dock/app-menu.hpp"
#include <map>
#include <string>
#include <vector>
#include <algorithm>

// Posted by bar.mm in integrated mode; object "PID END REVEAL SPACE", END in panel-local points
// (negative when the runtime retires). Sandboxed owners may post object strings.
static NSString *const menuNotification=@"org.mak4.panel.menu";
// The applet the panel draws for a tray item: one it tracks itself, or one whose
// icon the owner sends; nil when the owner's pixels show.
static NSString *drawnApplet(NSDictionary *item){
 NSString *applet=[item[@"applet"] isKindOfClass:NSString.class]?item[@"applet"]:nil;
 return applet && ([item[@"icon"] isKindOfClass:NSString.class] || tray_applets_known(applet.UTF8String))?applet:nil;
}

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
@property(nonatomic,readonly) NSArray *menuItems;
- (void)showItems:(NSArray *)items;
- (void)showApplication:(pid_t)pid screen:(NSRect)screen;
- (void)showApplication:(pid_t)pid screen:(NSRect)screen finished:(void (^)(void))finished;
- (void)showOwnerTitles:(NSArray *)titles port:(NSString *)port window:(NSInteger)window open:(NSInteger)open offset:(CGFloat)offset;
- (BOOL)showsOwner;
- (void)clear;
- (void)cancelMenu;
- (void)finishMenuWork;
@end
@implementation MAK4AXMenuView {
 struct mak4_menu_query *_query;
 NSMutableArray *_items; // {element,title,rect,enabled} or, from an owner runtime, {index,title,rect,enabled}
 NSArray *_owner; // the last owner titles shown, so an unchanged publish draws nothing
 NSString *_port;
 NSInteger _sourceWindow,_open;
 NSInteger _hovered;
 id _pressedElement;
 dispatch_group_t _menuWork;
 // Bumped by every cancel. A press queued before a cancel checks it and is not
 // sent; a press already in flight cannot be revoked here (AppKit opens the
 // menu later on the target's main loop, NSMenuItem accessibilityPerformAction:).
 std::atomic<unsigned long> _menuGeneration;
}
- (instancetype)initWithFrame:(NSRect)frame{if((self=[super initWithFrame:frame])){_items=[NSMutableArray new];_hovered=-1;_open=-1;_menuWork=dispatch_group_create();}return self;}
- (BOOL)isAccessibilityElement{return NO;}
- (void)dealloc{mak4_menu_query_stop(_query);}
- (BOOL)acceptsFirstMouse:(NSEvent *)event{(void)event;return YES;}
// Only titles take the mouse; tasks below keep their own input.
- (NSView *)hitTest:(NSPoint)point {
 NSPoint local=[self convertPoint:point fromView:self.superview];
 for(NSDictionary *item in _items)if(NSPointInRect(local,[item[@"rect"] rectValue]))return self;
 return nil;
}
- (CGFloat)menuEnd{NSDictionary *last=_items.lastObject;return last?NSMaxX([last[@"rect"] rectValue]):0;}
- (NSArray *)menuItems{return _items;}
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
- (BOOL)showsOwner{return _owner!=nil;}
- (void)clear{mak4_menu_query_stop(_query);_query=nullptr;[self cancelMenu];_owner=nil;_port=nil;_open=-1;if(!_items.count)return;[_items removeAllObjects];_hovered=-1;[self updateTrackingAreas];self.needsDisplay=YES;}
// An owner runtime's titles (bar.mm publishMenus), at its own rects shifted by offset; a press
// asks the owner to open that menu (remote-open), which it anchors at its pushed slot.
- (void)showOwnerTitles:(NSArray *)titles port:(NSString *)port window:(NSInteger)window open:(NSInteger)open offset:(CGFloat)offset {
 CGFloat height=NSHeight(self.superview.bounds); // the panel body, sized before the titles
 NSArray *key=@[titles ?: @[],port ?: @"",@(window),@(open),@(offset),@(height)];
 if([_owner isEqual:key])return;
 // A menu opening or closing changes only the open title: keep the titles, tracking
 // areas and hover, and redraw the two titles involved.
 if(_owner){
  bool same=true;for(NSUInteger i=0;same && i<key.count;++i)same=i==3 || [_owner[i] isEqual:key[i]];
  if(same){
   for(NSInteger index:{_open,open})if(index>=0 && (NSUInteger)index<_items.count)[self setNeedsDisplayInRect:[_items[(NSUInteger)index][@"rect"] rectValue]];
   _open=open;_owner=key;return;
  }
 }
 [self clear];
 for(NSUInteger i=0;i<titles.count;++i){
  NSDictionary *title=titles[i];
  NSRect rect=NSMakeRect([title[@"x"] doubleValue]+offset,0,[title[@"width"] doubleValue],height);
  [_items addObject:@{@"index":@(i),@"title":title[@"title"] ?: @"",@"enabled":title[@"enabled"] ?: @YES,@"rect":[NSValue valueWithRect:rect]}];
 }
 _owner=key;_port=[port copy];_sourceWindow=window;_open=open;
 // New tracking areas send no entry for a pointer already inside one.
 NSPoint pointer=self.window?[self convertPoint:self.window.mouseLocationOutsideOfEventStream fromView:nil]:NSMakePoint(-1,-1);
 for(NSUInteger i=0;i<_items.count;++i)if(NSPointInRect(pointer,[_items[i][@"rect"] rectValue]))_hovered=(NSInteger)i;
 [self updateTrackingAreas];self.needsDisplay=YES;
}
- (void)showApplication:(pid_t)pid screen:(NSRect)screen {
 [self showApplication:pid screen:screen finished:nil];
}
- (void)showApplication:(pid_t)pid screen:(NSRect)screen finished:(void (^)(void))finished {
 (void)screen;
 [self clear];__weak MAK4AXMenuView *weak=self;
 _query=mak4_menu_query_start(pid,AXUIElementCopyAttributeValue,^(CFArrayRef items){
  MAK4AXMenuView *owner=weak;if(!owner)return;
  [owner showItems:(__bridge NSArray *)items];if(finished)finished();
 });
}
- (void)showItems:(NSArray *)items {
 items=[items copy];[self clear];double x=self.contentLeft;
 for(NSDictionary *item in items){
  // MenuDelegate.qml:57-60: 6 pt margins on each side, with no column spacing.
  double width=ceil([item[@"title"] sizeWithAttributes:@{NSFontAttributeName:self.font}].width)+12;
  NSMutableDictionary *local=[item mutableCopy];local[@"rect"]=[NSValue valueWithRect:NSMakeRect(x,0,width,NSHeight(self.bounds))];
  [_items addObject:local];x+=width;
 }
 [self updateTrackingAreas];self.needsDisplay=YES;
}
- (void)updateTrackingAreas {
 for(NSTrackingArea *area in self.trackingAreas)if(area.owner==self)[self removeTrackingArea:area];
 for(NSUInteger i=0;i<_items.count;++i)[self addTrackingArea:[[NSTrackingArea alloc] initWithRect:[_items[i][@"rect"] rectValue] options:NSTrackingMouseEnteredAndExited|NSTrackingActiveAlways owner:self userInfo:@{@"index":@(i)}]];
 [super updateTrackingAreas];
}
- (void)mouseEntered:(NSEvent *)event{_hovered=[event.trackingArea.userInfo[@"index"] integerValue];self.needsDisplay=YES;}
- (void)mouseExited:(NSEvent *)event{if(_hovered==[event.trackingArea.userInfo[@"index"] integerValue]){_hovered=-1;self.needsDisplay=YES;}}
// As the owner runtime draws its titles (bar.mm): KDE's 6 pt margin, the line centred on its
// typographic height, the tray applets' Icon.active brightening while hovered or open.
- (void)drawRect:(NSRect)dirty {
 CGContextRef context=NSGraphicsContext.currentContext.CGContext;
 CGContextSaveGState(context);
 CGContextSetTextMatrix(context,CGAffineTransformIdentity);
 for(NSUInteger i=0;i<_items.count;++i){
  NSDictionary *item=_items[i];NSRect rect=[item[@"rect"] rectValue];
  if(!NSIntersectsRect(rect,dirty))continue;
  bool enabled=[item[@"enabled"] boolValue],highlighted=enabled && ((NSInteger)i==_hovered || (NSInteger)i==_open);
  NSAttributedString *text=[[NSAttributedString alloc] initWithString:item[@"title"] attributes:@{NSFontAttributeName:self.font,NSForegroundColorAttributeName:highlighted?self.highlightedText:self.foreground}];
  CTLineRef line=CTLineCreateWithAttributedString((__bridge CFAttributedStringRef)text);
  CGFloat ascent,descent;CTLineGetTypographicBounds(line,&ascent,&descent,nullptr);
  CGContextSetAlpha(context,enabled?1:0.45);
  CGContextSetTextPosition(context,NSMinX(rect)+6,round((NSHeight(self.bounds)-ascent-descent)/2+descent));
  CTLineDraw(line,context);CFRelease(line);
 }
 CGContextRestoreGState(context);
}
- (void)mouseDown:(NSEvent *)event {
 NSPoint point=[self convertPoint:event.locationInWindow fromView:nil];
 for(NSDictionary *item in _items)if(NSPointInRect(point,[item[@"rect"] rectValue]) && [item[@"enabled"] boolValue]){
  if(item[@"index"]){remoteSurface::command(_port,"remote-open",[NSString stringWithFormat:@"%ld %ld %.6f",(long)_sourceWindow,(long)[item[@"index"] integerValue],event.timestamp]);return;}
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
- (void)repairDock:(NSRunningApplication *)app;
@property(nonatomic) BOOL coordinatesStatus;
@property(nonatomic) BOOL ownsSessionEndpoint;
- (instancetype)initWithRoot:(NSString *)root configuration:(NSDictionary *)configuration;
- (void)start;
- (void)stop;
- (NSString *)status;
- (NSString *)fadeWindows;
- (void)publishFadeWindows;
- (void)revealSpace:(uint64_t)space;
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
 NSIndexSet *_currentPanels;
 std::map<uint64_t,double> _nativeReveals;
 BOOL _running;
 unsigned long _nativeRevealEvents;
 unsigned long _nativeFrameEvents,_nativeFractionalReveals;
 struct mak4_update_schedule _updates;
 nativePresentation::MenuVisibility _nativeVisibility;
 nativePresentation::StatusRegistrations _statusRegistrations;
 NSMutableSet<NSNumber *> *_statusPending;
 struct mak4_status_launches *_statusLaunches;
 nativePresentation::MenuFrames _nativeFrames;
 NSMutableArray *_observers,*_workspaceObservers;
 id _menuObserver;
 BOOL _appearanceSwitch;
 // Window events update coverage without a timed debounce.
 panelWindows::WindowMoves _moves;
 // The front app of each Space (target key), as WindowServer's per-Space front connection
 // (PKGManagedSpaceSetFrontConnection): set when an app becomes frontmost on that Space.
 struct mak4_space_state _spaceState;
 NSString *_frontsSent;
 BOOL _docked;
 // Each desktop keeps its own docked state; only the current desktop animates.
 // Another desktop's window keeps its last pose, so a switch shows the
 // destination as it was instead of animating it from the previous desktop.
 struct mak4_docking _docking;
 struct mak4_dock_session *_dockSession;
 struct mak4_owner_watch *_dockWatch;
 pid_t _dockPid;
 BOOL _dockReady,_watchingApplets;
 BOOL _watchingApplications;
 kdePanel::FloatingAnimation _floatingAnimation;
 BOOL _floatingFramePending;
 std::vector<double> _panelReveals;
 unsigned long _animationFrames;
 double _animationMax;
 // The window snapshot (Background::coverage) and touching answer only change with window,
 // app, Space or display events. Reveal frames reuse them: a snapshot waits ~12 ms for pending
 // window changes, which made every fullscreen reveal frame late.
 NSArray *_coverage;
 NSMutableDictionary<NSNumber *,NSArray *> *_coverageSpaces;
 unsigned long _snapshots;
 int _serverRevealToken;bool _serverRevealWatched;unsigned long _serverReveals; // WindowServer reveal wake-ups (server-companions.hpp)
 unsigned long _dockings;
 unsigned long _coverageNotices;
 NSUInteger _generation;
 pid_t _fallbackPid;
 NSArray *_fallbackItems;
 struct mak4_menu_query *_fallbackQuery;
 // Packed right to left: system tray grids, then application applets.
 std::vector<pid_t> _statusOrder;
 std::map<pid_t,bool> _statusTrayGrid;
 NSArray *_trayLayout;
 MAK4FadeSources *_fadeSources;
 double _trayWidth;
 int _trayThickness;
 std::map<pid_t,std::string> _statusSent;
 id _statusObserver;
 id _trayObserver;
 id _remoteMenuObserver;
 NSMutableDictionary<NSNumber *,NSArray *> *_traySurfaces;
 NSMutableDictionary<NSNumber *,NSMutableDictionary<NSNumber *,id> *> *_trayPixels;
 NSMutableDictionary<NSNumber *,NSValue *> *_ownerExits;
 mach_port_t _trayPixelPort;
 struct mak4_status_host *_trayTransport;
 BOOL _receivingStatusCapability;
 NSMutableDictionary<NSNumber *,NSNumber *> *_statusRebinds;
 unsigned long _trayPixelRejects;
 dispatch_source_t _trayPixelSource;
 id _trayPixelRetryObserver;
 MAK4SourceLayouts *_sourceLayouts;
 NSMutableDictionary<NSNumber *,NSArray *> *_menuSurfaces;
 NSUInteger _fallbackToken;
 nativePresentation::Overview _overview;
}
- (void)dealloc {
 if(_watchingApplets)tray_applets_unwatch();
 mak4_menu_query_stop(_fallbackQuery);
 if(_watchingApplications)[NSWorkspace.sharedWorkspace removeObserver:self forKeyPath:@"runningApplications"];
 mak4_dock_session_stop(_dockSession);
 mak4_owner_watch_stop(_dockWatch);
 mak4_docking_clear(&_docking);
 mak4_space_clear(&_spaceState);
 mak4_status_launches_stop(_statusLaunches);
 mak4_status_host_stop(_trayTransport);
 for(NSValue *watch in _ownerExits.allValues)mak4_owner_watch_stop((struct mak4_owner_watch *)watch.pointerValue);
 if(_trayPixelRetryObserver)[NSDistributedNotificationCenter.defaultCenter removeObserver:_trayPixelRetryObserver];
 if(_trayPixelSource)dispatch_source_cancel(_trayPixelSource);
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
  _fadeSources=[MAK4FadeSources new];
  _trayPixels=[NSMutableDictionary new];
  _statusRebinds=[NSMutableDictionary new];
  _ownerExits=[NSMutableDictionary new];
  _sourceLayouts=[MAK4SourceLayouts new];
  _menuSurfaces=[NSMutableDictionary new];
 }
 return self;
}
- (NSView *)compositionIn:(NSPanel *)window{for(NSView *view in window.contentView.subviews)if([view.identifier isEqual:@"mak4.panel-body"])return view;return nil;}
- (MAK4PanelPreview *)viewIn:(NSPanel *)window{for(NSView *view in [self compositionIn:window].subviews)if([view isKindOfClass:MAK4PanelPreview.class])return (MAK4PanelPreview *)view;return nil;}
- (BOOL)overviewActive{return _overview.active();}
- (NSString *)fadeWindows {
 NSMutableString *result=[NSMutableString new];
 uint64_t current=0;
 for(NSPanel *window in _windows){
  auto target=menuSpaces::target(window);
  if(!_spaceTargets.empty() && target.display==_spaceTargets.front().display && menuSpaces::current(target,_spaceTopology))current=target.parent;
  [result appendFormat:@"%u %llu\n",(uint32_t)window.windowNumber,(unsigned long long)target.parent];
 }
 if(_running)[result appendString:[_fadeSources windowsOnSpace:current]];
 return result;
}
- (void)publishFadeWindows {
 if(!self.ownsSessionEndpoint)return;
 _fadeSources.publicationPending=YES;
 CFMessagePortRef registry=CFMessagePortCreateRemote(nullptr,CFSTR("org.mak4.panel.fade"));
 if(!registry)return;
 NSData *data=[[self fadeWindows] dataUsingEncoding:NSUTF8StringEncoding];
 if(CFMessagePortSendRequest(registry,0,(__bridge CFDataRef)data,.01,0,nullptr,nullptr)==kCFMessagePortSuccess)_fadeSources.publicationPending=NO;
 CFRelease(registry);
}
- (NSString *)status {
 NSMutableString *report=[NSMutableString stringWithFormat:@"PASS: panel host replies; pid=%d space=%llu front=%d overview=%d nativeRevealEvents=%lu\n",getpid(),(unsigned long long)nativePresentation::space(),NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier,_overview.active(),_nativeRevealEvents];
 NSArray<NSRunningApplication *> *nativeDocks=[NSRunningApplication runningApplicationsWithBundleIdentifier:@"com.apple.dock"];
 [report appendFormat:@"  nativeDock=%@ pid=%d replacement=%@ appDockMenus=%zu\n",nativeDocks.count?@"running":@"stopped",nativeDocks.firstObject.processIdentifier,_dockReady?@"retired":@"pending",appMenu::registry().count()];
 [report appendFormat:@"  animationFrames=%lu animationMaxMs=%.3f\n",_animationFrames,_animationMax*1000];
 auto poses=[self poses];
 [report appendFormat:@"  nativeFrameEvents=%lu fractionalReveals=%lu\n",_nativeFrameEvents,_nativeFractionalReveals];
 for(NSUInteger i=0;i<_windows.count;++i){
  NSPanel *window=_windows[i];uint32_t display=[_screens[i].deviceDescription[@"NSScreenNumber"] unsignedIntValue];
  [report appendFormat:@"  display=%u space=%llu visible=%d onSpace=%d fullscreen=%d wall=%llu frame=%@ pose=%g\n",display,(unsigned long long)_spaceTargets[i].parent,window.visible,window.onActiveSpace,_spaceTargets[i].fullscreen,(unsigned long long)(_spaceTargets[i].fullscreen?_spaceTargets[i].space:0),NSStringFromRect(window.frame),i<poses.size()?poses[i]:-1.0];
  [report appendFormat:@"    panelHeight=%g nativeMenuHeight=%d docked=%d dockings=%lu coverageNotices=%lu watchedApps=%zu windowSnapshots=%lu serverReveals=%lu\n",menuSurface::surface(_configuration,_screens[i]).thickness,nativePresentation::menuBarHeight(display),_docked,_dockings,_coverageNotices,_moves.watched(),_snapshots,_serverReveals];
  NSUInteger trayLayers=0,menuLayers=0,rasterLayers=0,appletLayers=0;
  NSMutableString *trays=[NSMutableString new];
  for(NSView *child in [self compositionIn:window].subviews)if([child isKindOfClass:MAK4RemoteSurfaceView.class]){
   if([child.identifier hasPrefix:@"tray/"]){
    ++trayLayers;
    if(((MAK4RemoteSurfaceView *)child).pixels)++rasterLayers;
    if(((MAK4RemoteSurfaceView *)child).applet && child.layer.contents)++appletLayers;
    // Screen rect, top-left origin as CGWindowList and click tools use it.
    NSRect frame=[window convertRectToScreen:[child convertRect:child.bounds toView:nil]];
    CGFloat top=NSMaxY(NSScreen.screens.firstObject.frame);
    [trays appendFormat:@" %@={%g,%g %gx%g}",child.identifier,NSMinX(frame),top-NSMaxY(frame),NSWidth(frame),NSHeight(frame)];
    if(((MAK4RemoteSurfaceView *)child).applet)[trays appendFormat:@"=%s",((MAK4RemoteSurfaceView *)child).appletShown];
   }else if([child.identifier isEqual:@"remote-menu"])++menuLayers;
  }
  // Top-left origin, like the tray rects.
  [report appendFormat:@"    trayLayers=%lu rasterLayers=%lu appletLayers=%lu pixelRejects=%lu menuLayers=%lu popupEdge=%g%@\n",(unsigned long)trayLayers,(unsigned long)rasterLayers,(unsigned long)appletLayers,_trayPixelRejects,(unsigned long)menuLayers,NSMaxY(NSScreen.screens.firstObject.frame)-[self popupEdge:window],trays];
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
- (MAK4AXMenuView *)fallbackIn:(NSPanel *)window{for(NSView *view in [self compositionIn:window].subviews)if([view isKindOfClass:MAK4AXMenuView.class])return (MAK4AXMenuView *)view;return nil;}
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
 NSMutableSet *liveSpaces=[NSMutableSet new];
 for(const auto &target:_spaceTargets){[expanded addObject:target.screen];[liveSpaces addObject:@(target.key().c_str())];}
 mak4_space_retain(&_spaceState,&_docking,(__bridge CFSetRef)liveSpaces);[self postFronts];
 _screens=expanded;
 _background.prepare(_configuration);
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
  NSView *composition=[[NSView alloc] initWithFrame:NSMakeRect(0,0,NSWidth(surface.frame),surface.thickness)];
  composition.identifier=@"mak4.panel-body";composition.wantsLayer=YES;[clip addSubview:composition];
  MAK4PanelPreview *view=[[MAK4PanelPreview alloc] initWithRoot:_root model:_model];
  view.drawsChrome=YES;view.frame=composition.bounds;view.accessibilityLabel=@"Oxygen panel";
  view.drawsBackground=NO;
  NSMutableDictionary *bodyConfiguration=[_configuration mutableCopy];bodyConfiguration[@"floating"]=@NO;
  view.surfaceConfiguration=bodyConfiguration;
  __weak MAK4PanelHost *weakHost=self;view.trayChanged=^{[weakHost scheduleRevealMeasure];};
  view.autoresizingMask=NSViewNotSizable;
  NSRect body=composition.bounds;
  MAK4AXMenuView *fallback=[[MAK4AXMenuView alloc] initWithFrame:body];
  fallback.font=[NSFont menuBarFontOfSize:std::clamp([_configuration[@"fontSize"] ?: @14 doubleValue],8.0,32.0)];
  fallback.foreground=menuSurface::color(_configuration[@"text"],NSColor.whiteColor);
  fallback.panelAssets=_configuration[@"panelAssets"];
  fallback.highlightedText=appletHover::foreground(fallback.foreground);
  fallback.contentLeft=surface.geometry.content.left-surface.geometry.frame.x;
  if(_fallbackPid>0)[fallback showItems:_fallbackItems ?: @[]];
  [composition addSubview:view];[composition addSubview:fallback];window.contentView=clip;[view start];
  [_windows addObject:window];_displays.push_back(screen.frame);
 }
 for(NSPanel *window in previous){[[self fallbackIn:window] clear];[[self viewIn:window] stop];window.identifier=nil;[window orderOut:nil];[window close];}
 _background.poses=[self poses];
 _background.update(_configuration,NSIndexSet.indexSet,NSStatusWindowLevel,&_spaceTargets,_windows,false);
 [self publishFadeWindows];
 [self scheduleFrameRefresh];[self scheduleMeasure];
}
- (std::string)currentDesktop {
 for(const auto &target:_spaceTargets)if(!target.fullscreen && menuSpaces::current(target,_spaceTopology))return target.key();
 return {};
}
// The current desktop follows the docking animation; others keep their own state.
- (std::vector<double>)poses {
 std::vector<double> poses;double now=_floatingAnimation.value(CACurrentMediaTime());
 for(const auto &target:_spaceTargets){
  poses.push_back(mak4_docking_current(&_docking,target.key().c_str())?now:mak4_docking_saved(&_docking,target.key().c_str())?0:1);
 }
 return poses;
}
// Plasma prefers floating applets on a floating panel no window covers; fullscreen is docked.
- (bool)prefersFloatingApplets:(NSPanel *)window {
 auto target=menuSpaces::target(window);
 bool docked=target.fullscreen || mak4_docking_saved(&_docking,target.key().c_str());
 return menuSurface::panelConfig(menuSurface::presentationConfiguration(_configuration,target.fullscreen)).floating && !docked;
}
// The screen y where this panel's popups meet it (kdePanel::popupEdge), for every menu owner.
- (CGFloat)popupEdge:(NSPanel *)window {
 return mak4_panel_popup_edge(window);
}
// The system tray popup's margin (systemtray main.qml): largeSpacing while the panel prefers
// floating applets, as for popupEdge.
- (CGFloat)popupSpacing:(NSPanel *)window {return mak4_panel_popup_spacing(window);}
// A desktop switch makes the destination's own state current without animating it.
- (void)adoptDesktop:(const std::string &)key {
 if(!mak4_docking_adopt(&_docking,key.c_str()))return;
 _docked=_docking.docked;menuSurface::docked=_docked;
 _floatingAnimation={};_floatingAnimation.from=_floatingAnimation.target=_docked?0:1;
 menuSurface::floatingness=_floatingAnimation.target;
}
// Every visible component uses body-local coordinates. Only this compositor
// resolves the panel's screen geometry and pushes changed native input frames.
- (void)layoutPanels {
 double started=CACurrentMediaTime(),displayTime=0,contentTime=0,remoteTime=0;
 [CATransaction begin];[CATransaction setDisableActions:YES];
 auto poses=[self poses];double current=menuSurface::floatingness;
 NSMutableString *key=[NSMutableString new];
 for(double pose:poses)[key appendFormat:@"%d,",int(std::round(kdePanel::floatingGap*pose))];
 if(![_presentationKey isEqual:key]){
  _presentationKey=key;
  _background.poses=poses;
  _background.update(_configuration,NSIndexSet.indexSet,NSStatusWindowLevel,&_spaceTargets,_windows,false);
 }
 double backgroundEnd=CACurrentMediaTime();
 for(NSUInteger i=0;i<_windows.count;++i){
  NSPanel *window=_windows[i];const auto &target=_spaceTargets[i];
  menuSurface::floatingness=i<poses.size()?poses[i]:current;
  auto surface=menuSurface::surface(_configuration,_screens[i],target.fullscreen);
  auto popupConfig=menuSurface::panelConfig(menuSurface::presentationConfiguration(_configuration,target.fullscreen));
  bool floatingApplets=[self prefersFloatingApplets:window];
  mak4_panel_popup_set(window,NSMaxY(target.screen.frame)-kdePanel::popupEdge(popupConfig,surface.geometry,floatingApplets),floatingApplets?kdePanel::largeSpacing:0);
  NSRect frame=_background.baseFrames[i];
  frame.origin.y+=menuReveal::travel(i<_panelReveals.size()?_panelReveals[i]:1,surface.thickness);
  if(!NSEqualRects(window.frame,frame))[window setFrame:frame display:NO];
  NSView *composition=[self compositionIn:window];
  double contentStart=CACurrentMediaTime();
  NSRect body=NSMakeRect(NSMinX(surface.frame)-NSMinX(_background.baseFrames[i]),NSMinY(surface.frame)-NSMinY(_background.baseFrames[i]),NSWidth(surface.frame),surface.thickness);
  if(!NSEqualRects(composition.frame,body))composition.frame=body;
  MAK4PanelPreview *view=[self viewIn:window];
  if(!NSEqualRects(view.frame,composition.bounds))view.frame=composition.bounds;
  pid_t owner=mak4_space_owner(&_spaceState,target.key().c_str());auto end=_menuEnds.find(owner);
  view.taskApplet.activePID=@(owner);
  view.taskApplet.popupEdge=[self popupEdge:window];view.taskApplet.topEdge=menuSurface::panelConfig(_configuration).location==kdePanel::Location::Top;
  view.menuEnd=end!=_menuEnds.end()?end->second:[self fallbackIn:window].menuEnd;
  view.statusWidth=target.display==_spaceTargets.front().display?[self statusTotal]:0;
  [view layoutSubtreeIfNeeded];
  contentTime+=CACurrentMediaTime()-contentStart;
  double remoteStart=CACurrentMediaTime();
  [self layoutRemoteTray:window];[self layoutRemoteMenu:window owner:owner];
  remoteTime+=CACurrentMediaTime()-remoteStart;
  MAK4AXMenuView *fallback=[self fallbackIn:window];
  NSRect fallbackFrame=composition.bounds;fallbackFrame.origin.x=view.menuStart-fallback.contentLeft;
  fallbackFrame.size.width=std::max(0.0,(double)NSMaxX(composition.bounds)-fallbackFrame.origin.x);
  if(!NSEqualRects(fallback.frame,fallbackFrame))fallback.frame=fallbackFrame;
  double reveal=i<_panelReveals.size()?_panelReveals[i]:1;
  if(reveal<=0){if(window.visible)[window orderOut:nil];}
  else if(!window.visible)[window orderFrontRegardless];
  double displayStart=CACurrentMediaTime();[window.contentView displayIfNeeded];displayTime+=CACurrentMediaTime()-displayStart;
 }
 menuSurface::floatingness=current;
 double commitStart=CACurrentMediaTime();[CATransaction commit];
 [self postSourceLayouts];
 if(self.ownsSessionEndpoint)mak4_minimize_publish((__bridge void *)self);
 if(getenv("MAK4_PROFILE_PANEL"))fprintf(stderr,"panel geometry: background %.3f content %.3f remote %.3f display %.3f commit %.3f total %.3f ms\n",(backgroundEnd-started)*1000,contentTime*1000,remoteTime*1000,displayTime*1000,(CACurrentMediaTime()-commitStart)*1000,(CACurrentMediaTime()-started)*1000);
}
- (void)animatePanel {
 if(!_running || _overview.active())return;
 double started=CACurrentMediaTime();
 int previous=int(std::round(kdePanel::floatingGap*menuSurface::floatingness));
 menuSurface::floatingness=_floatingAnimation.value(started);
 int next=int(std::round(kdePanel::floatingGap*menuSurface::floatingness));
 [self scheduleFloatingFrame];
 if(previous!=next){
  [self layoutPanels];++_animationFrames;
  _animationMax=std::max(_animationMax,CACurrentMediaTime()-started);
 }
}
- (void)measure {
 mak4_update_begin(&_updates,MAK4_UPDATE_MEASURE,0);
 if(!_running || _overview.active())return;
 auto wanted=menuSpaces::targets(_spaceTopology);
 if(!wanted.empty() && menuSpaces::signature(wanted)!=menuSpaces::signature(_spaceTargets))[self buildWindows];
 [self adoptDesktop:[self currentDesktop]];
 if(mak4_update_coverage(&_updates)){++_snapshots;_coverageSpaces=[NSMutableDictionary new];_coverage=menuSurface::Background::coverage(_configuration);[self updateTouching:_coverage];}
 menuSurface::floatingness=_floatingAnimation.value(CACurrentMediaTime());
 [self scheduleFloatingFrame];
 pid_t front=NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier;
 bool announced=_menuEnds.count(front);
 [self updateFallback:announced?0:front];
 _panelReveals.clear();
 NSMutableIndexSet *current=[NSMutableIndexSet new];NSUInteger panelIndex=0;
 for(const auto &target:_spaceTargets){
  bool active=menuSpaces::current(target,_spaceTopology);
  if(active)[current addIndex:panelIndex];++panelIndex;
  double reveal=1;
  if(target.fullscreen){
   reveal=0;
   if(active){
    auto state=_nativeReveals.find(target.space);
    reveal=state!=_nativeReveals.end()?state->second:nativePresentation::spaceReveal(target.space,nativePresentation::visible()?1:0);
   }
  }
  _panelReveals.push_back(reveal);
  mak4_space_select_owner(&_spaceState,target.key().c_str(),active?front:0);
 }
 _currentPanels=current;
 [self layoutPanels];
 _background.applyAppearance(_configuration,_coverage,current,^bool(NSRect region,uint64_t space){
  return [self covers:_coverage region:region space:space];
 },!_appearanceSwitch);
 _appearanceSwitch=NO;
 [self postStatusLayout];[self scheduleFloatingFrame];
}
// Panel.qml:86-123 and 191: a floating panel is "covered" while an ordinary visible window of
// the current desktop intersects the panel window moved 1 px in from its edge
// (dogdeGeometryByDistance(+1)); the raw answer is debounced by 10 ms. Covered, it docks
// (floatPanel false, Panel.qml:196-214) and every surface takes the attached layout
// (menuSurface::docked). The region is always the floating window, so docking cannot undock
// itself. WindowServer reserves only the thickness (Plasma's exclusive zone), so a window can
// reach the floating gap, which docks the panel; nothing ever sits behind it.
// During a Space switch WindowServer shows both desktops' windows. Only windows of
// the evaluated desktop can touch its panel; the destination's would dock it in passing.
- (bool)covers:(NSArray *)list region:(NSRect)region space:(uint64_t)space {
 return [self covers:list region:region space:space touching:nullptr];
}
// With touching, collects every window that covers instead of stopping at the first.
- (bool)covers:(NSArray *)list region:(NSRect)region space:(uint64_t)space touching:(std::vector<uint32_t> *)touching {
 using Spaces=CFArrayRef(*)(uint32_t,uint32_t,CFArrayRef);using Connection=uint32_t(*)();
 static Spaces spacesFor=(Spaces)dlsym(RTLD_DEFAULT,"SLSCopySpacesForWindows");
 static Connection connection=(Connection)dlsym(RTLD_DEFAULT,"SLSMainConnectionID");
 static bool admitted=spacesFor && connection && nativePresentation::matchingSkyLight((void *)spacesFor);
 double reference=menuSurface::primaryHeight();
 bool covered=false;
 for(NSDictionary *info in list){
  if(!mak4_window_covers((__bridge CFDictionaryRef)info,NSRectToCGRect(region),reference))continue;
  NSNumber *window=info[(id)kCGWindowNumber];
  bool here=!admitted || !space;
  if(!here){
   NSArray *spaces=_coverageSpaces[window];
   if(!spaces){
    spaces=CFBridgingRelease(spacesFor(connection(),7,(__bridge CFArrayRef)@[window])) ?: @[];
    _coverageSpaces[window]=spaces;
   }
   for(NSNumber *candidate in spaces)if(candidate.unsignedLongLongValue==space)here=true;
  }
  if(!here)continue;
  covered=true;
  if(!touching)return true;
  touching->push_back(window.unsignedIntValue);
 }
 return covered;
}
// AppKit's fullscreen exit leaves a display-sized transition window up as the Space
// changes, and closing a window may raise no AX event: no window moves, so the
// touching windows are watched and leaving the screen re-measures (0x330, 0x324).
- (void)updateTouching:(NSArray *)coverage {
 if(!_docking.desktop || !*_docking.desktop)return;
 bool touching=false;
 std::vector<uint32_t> windows;
 if([_configuration[@"integrated"] boolValue] && [_configuration[@"floating"] boolValue]){
  NSArray *list=coverage ?: menuSurface::coverageWindows();
  for(const auto &target:_spaceTargets){
   if(target.fullscreen || !target.screen || !menuSpaces::current(target,_spaceTopology))continue;
   NSRect screen=target.screen.frame;
   auto floating=menuSurface::surface(_configuration,screen,menuSurface::fixedMargins(_configuration));
   NSRect region=menuSurface::dodgeRegion(floating.window,screen,menuSurface::location(_configuration),1);
   touching=[self covers:list region:region space:target.space touching:&windows] || touching;
  }
 }
 _nativeFrames.watchCoverage(windows.data(),windows.size());
 [self setTouching:touching];
}
- (void)setTouching:(bool)touching {
 if(!mak4_docking_touch(&_docking,touching))return;
 _docked=_docking.docked;menuSurface::docked=_docked;++_dockings;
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
  if(owner->_running && owner->_generation==generation)[owner animatePanel];
 });
}
// The frontmost app becomes the front of every current Space (one per display).
- (void)recordFront {
 pid_t pid=NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier;
 if(pid<=0)return;
 for(const auto &target:menuSpaces::targets(_spaceTopology))
  if(menuSpaces::current(target,_spaceTopology))mak4_space_set_front(&_spaceState,target.key().c_str(),pid);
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
    if(target.space==space.unsignedLongLongValue && !mak4_space_front(&_spaceState,target.key().c_str()))mak4_space_set_front(&_spaceState,target.key().c_str(),pid);
  }
 }
 [self recordFront];
}
// "KEY=PID ..." to every Global Menu runtime: each keeps its menu on the Spaces it fronts, so a
// Space already shows its menu while it slides in (as WindowServer's per-Space menu bars do).
- (void)postFronts {
 NSString *message=CFBridgingRelease(mak4_space_fronts(&_spaceState));
 if([message isEqual:_frontsSent])return;
 _frontsSent=message;
 [NSDistributedNotificationCenter.defaultCenter postNotificationName:@"org.mak4.panel.fronts" object:message userInfo:nil deliverImmediately:YES];
}
// Owners lay their items out at the current Space's thickness (postStatusLayout).
- (int)trayThickness {
 for(NSPanel *window in _windows){
  auto target=menuSpaces::target(window);
  if(menuSpaces::current(target,_spaceTopology))return menuSurface::surface(_configuration,target.screen,target.fullscreen).thickness;
 }
 return menuSurface::panelConfig(_configuration).thickness;
}
- (NSArray *)trayLayout {
 int thickness=[self trayThickness];
 if(thickness!=_trayThickness){_trayThickness=thickness;_trayLayout=nil;}
 if(!_trayLayout){
  NSMutableArray *groups=[NSMutableArray new];
  for(pid_t pid:_statusOrder){
   auto grid=_statusTrayGrid.find(pid);
   [groups addObject:@{@"pid":@(pid),@"grid":@(grid!=_statusTrayGrid.end() && grid->second),@"surfaces":_traySurfaces[@(pid)]?:@[]}];
  }
  _trayLayout=mak4_tray_layout(groups,thickness,&_trayWidth);
 }
 return _trayLayout;
}
- (double)statusTotal{[self trayLayout];return _trayWidth;}
- (BOOL)sendStatusCommand:(NSString *)port command:(const char *)verb argument:(NSString *)argument {
 int direct=port.length?mak4_status_host_command(_trayTransport,port.UTF8String,verb,argument.UTF8String):-1;
 return direct>=0?direct:remoteSurface::command(port,verb,argument);
}
- (void)remoteChanged:(NSString *)message kind:(NSString *)kind {
 NSDictionary *data=remoteSurface::decode(message);
 if(![data isKindOfClass:NSDictionary.class] || ![data[@"pid"] isKindOfClass:NSNumber.class] ||
    ![data[@"surfaces"] isKindOfClass:NSArray.class])return;
 pid_t pid=[data[@"pid"] intValue];if(pid<=0)return;
 if([kind isEqual:@"tray"] && !_receivingStatusCapability && mak4_status_host_has_pid(_trayTransport,pid))return;
 if([kind isEqual:@"tray"]){if(self.coordinatesStatus){
  _traySurfaces[@(pid)]=data[@"surfaces"];[self watchOwner:pid];
  if([_fadeSources updateSurfaces:_traySurfaces])[self publishFadeWindows];
  _trayLayout=nil;
  // A publishing owner is listening: its next layout is sent again, however the last one went.
  for(NSDictionary *item in data[@"surfaces"])if([item isKindOfClass:NSDictionary.class] && [item[@"port"] isKindOfClass:NSString.class])[_sourceLayouts forgetPort:item[@"port"]];
  NSMutableSet *wanted=[NSMutableSet new];
  for(NSDictionary *item in data[@"surfaces"])if([item[@"raster"] boolValue])[wanted addObject:item[@"window"]];
  NSMutableDictionary *pixels=_trayPixels[@(pid)];
  NSArray *retired=CFBridgingRelease(mak4_retired_set_keys((__bridge CFDictionaryRef)pixels,(__bridge CFSetRef)wanted));
  if(retired.count)[pixels removeObjectsForKeys:retired];
  if(self.ownsSessionEndpoint)[self statusItemsChanged];
 }}
 else if([kind isEqual:@"menu"]){
  if(![data[@"end"] isKindOfClass:NSNumber.class])return;
  if([data[@"end"] doubleValue]<0){[_menuSurfaces removeObjectForKey:@(pid)];_menuEnds.erase(pid);[self releaseIdleOwner:pid];}
  else{_menuSurfaces[@(pid)]=data[@"surfaces"];_menuEnds[pid]=[data[@"end"] doubleValue];[self watchOwner:pid];}
 }else return;
 [self scheduleRevealMeasure];
}
- (void)layoutRemoteMenu:(NSPanel *)window owner:(pid_t)pid {
 auto target=menuSpaces::target(window);
 NSDictionary *selected=nil;
 for(NSDictionary *item in _menuSurfaces[@(pid)])if([item[@"target"] isEqual:@(target.key().c_str())]){selected=item;break;}
 MAK4RemoteSurfaceView *remote=nil;
 for(NSView *candidate in [self compositionIn:window].subviews)if([candidate.identifier isEqual:@"remote-menu"]){remote=(MAK4RemoteSurfaceView *)candidate;break;}
 MAK4AXMenuView *titles=[self fallbackIn:window];
 if(!selected){[remote removeFromSuperview];if(titles.showsOwner)[titles clear];titles.hidden=NO;return;}
 if(!remote){remote=[MAK4RemoteSurfaceView new];remote.identifier=@"remote-menu";[[self compositionIn:window] addSubview:remote];}
 remote.owner=pid;remote.port=[selected[@"port"] isKindOfClass:NSString.class]?selected[@"port"]:nil;remote.sourceWindow=[selected[@"window"] integerValue];
 MAK4PanelPreview *view=[self viewIn:window];
 remote.frame=NSMakeRect(view.menuStart-[selected[@"inset"] doubleValue],0,[selected[@"width"] doubleValue],[selected[@"height"] doubleValue]);
 remote.hidden=!view.contentFits;
 [titles showOwnerTitles:[selected[@"titles"] isKindOfClass:NSArray.class]?selected[@"titles"]:@[] port:remote.port window:remote.sourceWindow
                    open:[selected[@"open"] integerValue] offset:titles.contentLeft-[selected[@"inset"] doubleValue]];
 titles.hidden=!view.contentFits;
}
- (void)layoutRemoteTray:(NSPanel *)window {
 MAK4PanelPreview *view=[self viewIn:window];
 double right=view.trayRight;
 double bottom=0;
 auto target=menuSpaces::target(window);
 NSArray *items=!_spaceTargets.empty() && target.display==_spaceTargets.front().display?[self trayLayout]:@[];
 NSColor *color=[self fallbackIn:window].foreground;
 if(!mak4_panel_tray_changed([self compositionIn:window],items,NSMakeRect(right,bottom,NSWidth(view.bounds),NSHeight(view.bounds)),color))return;
 NSMutableSet<NSString *> *wanted=[NSMutableSet new];
 for(NSDictionary *item in items){
   pid_t pid=[item[@"pid"] intValue];
   NSString *key=item[@"key"];[wanted addObject:key];
   MAK4RemoteSurfaceView *remote=(MAK4RemoteSurfaceView *)mak4_panel_child([self compositionIn:window],key,^NSView *{return [MAK4RemoteSurfaceView new];});
   remote.owner=pid;remote.sourceWindow=[item[@"window"] integerValue];
   remote.port=[item[@"port"] isKindOfClass:NSString.class]?item[@"port"]:nil;
   remote.pixelsScale=[item[@"scale"] doubleValue];
   remote.raster=[item[@"raster"] boolValue];
   mak4_tray_accessibility_metadata(remote,item);
   NSString *applet=drawnApplet(item);
   remote.applet=applet;
   remote.appletIcon=applet && [item[@"icon"] isKindOfClass:NSString.class]?item[@"icon"]:nil;
   remote.appletLabel=remote.appletIcon && [item[@"label"] isKindOfClass:NSString.class]?item[@"label"]:nil;
   remote.pixels=remote.raster && !applet?_trayPixels[@(pid)][item[@"window"]]:nil;
   if(!remote.statusCommand){
    __weak MAK4PanelHost *weak=self;__weak MAK4RemoteSurfaceView *weakRemote=remote;
    remote.statusCommand=^BOOL(const char *verb,NSString *argument){return [weak sendStatusCommand:weakRemote.port command:verb argument:argument];};
   }
   if(applet && _trayPixels[@(pid)][item[@"window"]])[_trayPixels[@(pid)] removeObjectForKey:item[@"window"]];
   remote.frame=NSMakeRect(right+[item[@"x"] doubleValue],bottom+[item[@"y"] doubleValue],[item[@"width"] doubleValue],[item[@"height"] doubleValue]);
   if(applet){remote.appletColor=color;[remote drawApplet];}
 }
 mak4_panel_remove_children([self compositionIn:window],wanted);
}
// Posted with every panel frame, motion included; an owner hears only a changed list.
- (void)postSourceLayouts {
 NSMutableDictionary<NSString *,NSMutableArray *> *layouts=[NSMutableDictionary new];
 // Every owner's port gets its list, so a source no longer shown leaves its slot.
 for(NSDictionary *surfaces in @[_traySurfaces,_menuSurfaces])for(NSNumber *pid in surfaces)for(NSDictionary *item in surfaces[pid]){
  NSString *port=item[@"port"];if([port isKindOfClass:NSString.class] && port.length && !layouts[port])layouts[port]=[NSMutableArray new];
 }
 if(_running && !_overview.active())for(NSUInteger windowIndex=0;windowIndex<_windows.count;++windowIndex){
  NSPanel *window=_windows[windowIndex];
  if(!window.visible)continue;
  NSNumber *scale=nil,*spacing=nil,*popup=nil;
  // Tray sources are one window each and follow the current Space; every Space keeps its
  // own menu owner placed, so a switch shows that Space's titles with their anchor ready.
  bool current=[_currentPanels containsIndex:windowIndex];
  for(NSView *child in [self compositionIn:window].subviews){
   if(![child isKindOfClass:MAK4RemoteSurfaceView.class])continue;
   MAK4RemoteSurfaceView *remote=(MAK4RemoteSurfaceView *)child;
   if(!([remote.identifier hasPrefix:@"tray/"] || [remote.identifier isEqual:@"remote-menu"]) || !remote.port.length || !layouts[remote.port] || remote.hidden)continue;
   if([remote.identifier hasPrefix:@"tray/"] && !current)continue;
   if(!scale){
    scale=@(window.backingScaleFactor);spacing=@([self popupSpacing:window]);
    CGFloat edge=[self popupEdge:window];popup=std::isfinite(edge)?@(edge):nil;
   }
   NSRect frame=[window convertRectToScreen:[remote convertRect:remote.bounds toView:nil]];
   NSValue *cell=remote.raster && [remote.identifier hasPrefix:@"tray/"]?[NSValue valueWithSize:remote.bounds.size]:nil;
   NSDictionary *placement=CFBridgingRelease(mak4_layout_placement(
    (__bridge CFTypeRef)@(remote.sourceWindow),
    (__bridge CFTypeRef)[NSValue valueWithRect:frame],
    (__bridge CFTypeRef)scale,(__bridge CFTypeRef)spacing,
    (__bridge CFTypeRef)popup,(__bridge CFTypeRef)cell,1,remote.applet!=nil));
   if(!placement)return;
   [layouts[remote.port] addObject:placement];
  }
 }
 // A raster item publishes once the host knows it, shown or not: its pixels
 // depend only on its cell, and a hidden panel must not leave it blank.
 // The layout passes before this keep the cached cells current.
 NSValue *hiddenFrame=nil;
 NSNumber *hiddenScale=nil;
 if(_running)for(NSDictionary *item in _trayLayout?:[self trayLayout]){
  NSString *port=item[@"port"];
  if(![item[@"raster"] boolValue] || ![port isKindOfClass:NSString.class] || !layouts[port])continue;
  if(mak4_layout_has_window((__bridge CFArrayRef)layouts[port],(__bridge CFTypeRef)item[@"window"]))continue;
  if(!hiddenFrame){
   hiddenFrame=[NSValue valueWithRect:NSZeroRect];
   hiddenScale=@(_windows.count?_windows.firstObject.backingScaleFactor:NSScreen.mainScreen.backingScaleFactor);
  }
  NSValue *cell=[NSValue valueWithSize:NSMakeSize([item[@"width"] doubleValue],[item[@"height"] doubleValue])];
  NSDictionary *placement=CFBridgingRelease(mak4_layout_placement(
   (__bridge CFTypeRef)item[@"window"],(__bridge CFTypeRef)hiddenFrame,
   (__bridge CFTypeRef)hiddenScale,NULL,NULL,(__bridge CFTypeRef)cell,
   0,drawnApplet(item)!=nil));
  if(!placement)return;
  [layouts[port] addObject:placement];
 }
 NSMutableSet *trayPorts=[NSMutableSet new];
 for(NSNumber *pid in _traySurfaces)for(NSDictionary *item in _traySurfaces[pid])if([item[@"port"] isKindOfClass:NSString.class])[trayPorts addObject:item[@"port"]];
 [_sourceLayouts publish:layouts sender:^BOOL(NSString *port,NSArray *frames){
  if([self sendStatusCommand:port command:"remote-layout" argument:remoteSurface::encode(frames)])return YES;
  if(mak4_status_host_has(_trayTransport,port.UTF8String))return NO;
  // A sandboxed tray owner registers no control port; it hears its layout as a notification.
  if([trayPorts containsObject:port]){
   [NSDistributedNotificationCenter.defaultCenter postNotificationName:remoteSurface::channel(@"org.mak4.panel.source-layout")
    object:remoteSurface::encode(@{@"port":port,@"frames":frames}) userInfo:nil deliverImmediately:YES];
   return YES;
  }
  return NO;
 }];
}
// Producer dimensions and lifecycle stay separate from pushed input frames.
- (void)postStatusLayout {
 if(!self.coordinatesStatus)return;
 NSPanel *window=nil;
 for(NSPanel *candidate in _windows)if(menuSpaces::current(menuSpaces::target(candidate),_spaceTopology)){window=candidate;break;}
 if(!window)return;
 auto target=menuSpaces::target(window);
 int thickness=[self trayThickness];
 double bodyY=0,right=0;
 bool visible=window.visible;
 for(pid_t pid:_statusOrder){
  char message[160];snprintf(message,sizeof message,"%d %.2f %.2f %.2f %d %llu %d",pid,right,bodyY,(double)thickness,visible?1:0,(unsigned long long)target.parent,_overview.active()?1:0);
  if(_statusSent[pid]==message)continue;
  // To the owner alone once its surfaces name its port; a broadcast reaches every owner.
  NSString *port=[_traySurfaces[@(pid)].firstObject[@"port"] isKindOfClass:NSString.class]?_traySurfaces[@(pid)].firstObject[@"port"]:nil;
  int direct=mak4_status_host_command_pid(_trayTransport,pid,"remote-status-layout",message);
  if(direct==1 || (direct<0 && [self sendStatusCommand:port command:"remote-status-layout" argument:@(message)]))_statusSent[pid]=message;
  else if(direct<0){
   [NSDistributedNotificationCenter.defaultCenter postNotificationName:@"org.mak4.panel.status-layout" object:@(message) userInfo:nil deliverImmediately:YES];
   _statusSent[pid]=message;
  }
 }
}
- (void)ownerExited:(pid_t)pid {
 NSValue *watch=_ownerExits[@(pid)];mak4_owner_watch_stop((struct mak4_owner_watch *)watch.pointerValue);
 [_ownerExits removeObjectForKey:@(pid)];
 _moves.forget(pid);mak4_space_forget_pid(&_spaceState,pid);[self postFronts];
 [self menuChanged:[NSString stringWithFormat:@"%d -1",pid]];
 [self statusOwnerExited:pid];[self scheduleMeasure];
}
- (void)statusOwnerExited:(pid_t)pid {
 [_statusRebinds removeObjectForKey:@(pid)];
 mak4_status_host_forget(_trayTransport,pid);
 mak4_status_record_forget([[[self statusState] stringByAppendingPathComponent:@"status.pids"] fileSystemRepresentation],pid);
 [self statusChanged:[NSString stringWithFormat:@"%d -1",pid]];
}
// Every PID that leaves menu or tray content here is watched until it exits, so the
// content is bounded to live owners even when a notification races the exit. The
// watch checks the PID's birth, so a reused PID is a new owner.
- (void)watchOwner:(pid_t)pid {
 NSNumber *key=@(pid);NSValue *old=_ownerExits[key];
 auto previous=(struct mak4_owner_watch *)old.pointerValue;
 __weak MAK4PanelHost *weak=self;
 auto watch=mak4_owner_watch_update(previous,pid,^(const struct mak4_owner_watch *token){
  MAK4PanelHost *owner=weak;
  if(owner && [owner->_ownerExits[key] pointerValue]==token)[owner ownerExited:pid];
 });
 if(!watch)[_ownerExits removeObjectForKey:key];
 else if(watch!=previous)_ownerExits[key]=[NSValue valueWithPointer:watch];
}
// An owner with no menu or tray content left needs no watch.
- (void)releaseIdleOwner:(pid_t)pid {
 NSNumber *key=@(pid);
 if(_menuEnds.count(pid) || _menuSurfaces[key] || _traySurfaces[key] || _trayPixels[key] ||
    std::find(_statusOrder.begin(),_statusOrder.end(),pid)!=_statusOrder.end())return;
 NSValue *watch=_ownerExits[key];mak4_owner_watch_stop((struct mak4_owner_watch *)watch.pointerValue);
 [_ownerExits removeObjectForKey:key];
}
- (void)statusChanged:(NSString *)object {
 NSArray<NSString *> *parts=[object componentsSeparatedByString:@" "];if(parts.count!=2 && parts.count!=3)return;
 pid_t pid=(pid_t)parts[0].intValue;double width=parts[1].doubleValue;if(pid<=0 || !std::isfinite(width))return;
 if(!_receivingStatusCapability && mak4_status_host_has_pid(_trayTransport,pid))return;
 auto known=std::find(_statusOrder.begin(),_statusOrder.end(),pid);
 _trayLayout=nil;
 if(width<0){
  [_statusRebinds removeObjectForKey:@(pid)];
  if(known!=_statusOrder.end())_statusOrder.erase(known);
  _statusTrayGrid.erase(pid);_statusSent.erase(pid);
  [_traySurfaces removeObjectForKey:@(pid)];[_trayPixels removeObjectForKey:@(pid)];
  if([_fadeSources updateSurfaces:_traySurfaces])[self publishFadeWindows];
  [self releaseIdleOwner:pid];
 }
 else {
  if(known==_statusOrder.end())_statusOrder.push_back(pid);
  _statusTrayGrid[pid]=parts.count==3 && parts[2].boolValue;
  std::stable_partition(_statusOrder.begin(),_statusOrder.end(),[&](pid_t owner){return _statusTrayGrid[owner];});
  _statusSent.erase(pid);
  [self watchOwner:pid];
 }
 [self scheduleRevealMeasure];
}
// A runtime announces on activation within milliseconds; only an app that stays
// silent for this grace period gets the AX fallback (no flash for injected apps).
// The menu query runs off the main thread, so an unresponsive application never
// holds coverage or rendering.
- (void)updateFallback:(pid_t)pid {
 if(pid==_fallbackPid)return;
 mak4_menu_query_stop(_fallbackQuery);_fallbackQuery=nullptr;_fallbackItems=nil;
 _fallbackPid=pid;NSUInteger token=++_fallbackToken;
 for(NSPanel *window in _windows)[[self fallbackIn:window] clear];
 if(!pid || pid==getpid())return;
 __weak MAK4PanelHost *weak=self;
 dispatch_after(dispatch_time(DISPATCH_TIME_NOW,(int64_t)(0.2*NSEC_PER_SEC)),dispatch_get_main_queue(),^{
  MAK4PanelHost *owner=weak;if(!owner || owner->_fallbackToken!=token || owner->_menuEnds.count(pid))return;
  owner->_fallbackQuery=mak4_menu_query_start(pid,AXUIElementCopyAttributeValue,^(CFArrayRef items){
   MAK4PanelHost *host=weak;if(!host || host->_fallbackToken!=token || host->_menuEnds.count(pid))return;
   host->_fallbackItems=(__bridge NSArray *)items;
   for(NSPanel *window in host->_windows)[[host fallbackIn:window] showItems:host->_fallbackItems];
   [host scheduleMeasure];
  });
 });
}
- (BOOL)coverageDirty {return _updates.coverage_dirty!=0;}
// After an event that can move, show or hide windows: re-reads them.
- (void)scheduleMeasure {mak4_update_invalidate(&_updates);[self scheduleRevealMeasure];}
// Reveal progress only: panel positions move, the windows under them do not.
- (void)scheduleRevealMeasure {
 uint64_t ticket=mak4_update_request(&_updates,MAK4_UPDATE_MEASURE,0);
 if(!ticket)return;
 __weak MAK4PanelHost *weak=self;
 CFRunLoopPerformBlock(CFRunLoopGetMain(),kCFRunLoopCommonModes,^{
  MAK4PanelHost *owner=weak;
  if(owner && mak4_update_begin(&owner->_updates,MAK4_UPDATE_MEASURE,ticket))[owner measure];
 });CFRunLoopWakeUp(CFRunLoopGetMain());
}
- (void)scheduleFrameRefresh {[self scheduleFrameRefreshWithCoverage:YES];}
- (void)scheduleFrameRefreshWithCoverage:(BOOL)changed {
 uint64_t ticket=mak4_update_request(&_updates,MAK4_UPDATE_FRAMES,changed);
 if(!ticket)return;
 __weak MAK4PanelHost *weak=self;
 CFRunLoopPerformBlock(CFRunLoopGetMain(),kCFRunLoopCommonModes,^{
  MAK4PanelHost *owner=weak;
  if(!owner || !mak4_update_begin(&owner->_updates,MAK4_UPDATE_FRAMES,ticket))return;
  if(owner->_running){owner->_spaceTopology=nativePresentation::managedDisplays();owner->_nativeFrames.refresh();[owner scheduleRevealMeasure];}
 });CFRunLoopWakeUp(CFRunLoopGetMain());
}
- (void)menuChanged:(NSString *)object {
 struct Mak4MenuNotice notice;
 if(!mak4_menu_notice(object.UTF8String,&notice))return;
 pid_t pid=notice.pid;double end=notice.end;
 if(!notice.bounds){if(pid==NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier)[self revealSpace:notice.space];return;}
 bool changed=!_menuEnds.count(pid) || _menuEnds[pid]!=end;
 if(end<0){_menuEnds.erase(pid);[_menuSurfaces removeObjectForKey:@(pid)];[self releaseIdleOwner:pid];}
 else{if(!_menuEnds.count(pid)){_frontsSent=nil;[self postFronts];}_menuEnds[pid]=end;[self watchOwner:pid];}
 if(pid==NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier){
  if(changed)[self scheduleRevealMeasure];
  else if(notice.reveal)[self revealSpace:notice.space];
 }
}
// Space 0: every current fullscreen target, for a wake-up that names no Space.
- (void)revealSpace:(uint64_t)space {
 if(!_running || _overview.active())return;
 if(_panelReveals.size()!=_spaceTargets.size()){[self scheduleRevealMeasure];return;}
 bool changed=false;
 for(NSUInteger i=0;i<_spaceTargets.size();++i){
  const auto &target=_spaceTargets[i];
  if(!target.fullscreen || (space && target.space!=space && target.parent!=space) || ![_currentPanels containsIndex:i])continue;
  double amount=nativePresentation::spaceReveal(target.space,-1);if(amount<0)continue;
  _nativeReveals[target.space]=amount;_panelReveals[i]=amount;
  changed|=mak4_panel_reveal(_windows[i],_background.baseFrames[i],amount,NSHeight([self compositionIn:_windows[i]].bounds));
 }
 if(changed)[self postSourceLayouts];
}
// The status-owner record mak4 panel on writes and panel off restores from.
- (NSString *)statusState {
 const char *temporary=getenv("TMPDIR");
 return [@(temporary && *temporary?temporary:"/tmp") stringByAppendingPathComponent:@"mak4/panel"];
}
// A disposable owner started with MAK4_PANEL_CHANNEL (remote-surface.hpp) stays apart from
// this host; its exec-time environment follows argv in KERN_PROCARGS2.
static bool disposableOwner(pid_t pid){
 int mib[3]={CTL_KERN,KERN_PROCARGS2,pid};size_t size=0;
 if(sysctl(mib,3,nullptr,&size,nullptr,0) || size<sizeof(int))return false;
 std::string arguments(size,'\0');
 if(sysctl(mib,3,arguments.data(),&size,nullptr,0))return false;
 arguments.resize(size);
 return arguments.find(std::string("\0MAK4_PANEL_CHANNEL=",20))!=std::string::npos;
}
// An owner that registers a status item after panel on gets the status runtime, as the
// owners present then did: the same command, log and record.
- (void)statusItemsChanged {
 if(!_running || !self.coordinatesStatus)return;
 NSString *state=[self statusState],*record=[state stringByAppendingPathComponent:@"status.pids"];
 NSMutableSet<NSNumber *> *hosted=[NSMutableSet new];
 for(NSString *line in [[NSString stringWithContentsOfFile:record encoding:NSUTF8StringEncoding error:nil] ?: @"" componentsSeparatedByString:@"\n"])
  if(line.intValue>0)[hosted addObject:@(line.intValue)];
 NSArray *windows=CFBridgingRelease(CGWindowListCopyWindowInfo(kCGWindowListOptionAll,kCGNullWindowID));
 NSMutableSet<NSNumber *> *owners=[NSMutableSet new];
 for(NSDictionary *window in windows)if([window[(id)kCGWindowLayer] intValue]==25)[owners addObject:window[(id)kCGWindowOwnerPID]];
 [owners addObjectsFromArray:_traySurfaces.allKeys];
 if(!_statusPending)_statusPending=[NSMutableSet new];
 for(NSNumber *pid in owners){
  NSString *port=[_traySurfaces[pid].firstObject[@"port"] isKindOfClass:NSString.class]?_traySurfaces[pid].firstObject[@"port"]:nil;
  if((port.length && mak4_status_host_has(_trayTransport,port.UTF8String)) || ([hosted containsObject:pid] && !port.length) || [_statusPending containsObject:pid] || pid.intValue==getpid())continue;
  char path[PROC_PIDPATHINFO_MAXSIZE]={0};
  if(proc_pidpath(pid.intValue,path,sizeof path)<=0 || strstr(path,"WindowServer") || disposableOwner(pid.intValue))continue;
  uint64_t birth=mak4_status_owner_birth(pid.intValue);if(!birth)continue;
  if(port.length && [_statusRebinds[pid] unsignedLongLongValue]==birth)continue;
  if(port.length)_statusRebinds[pid]=@(birth);
  [_statusPending addObject:pid];
  [self watchOwner:pid.intValue];
  __weak MAK4PanelHost *weak=self;
  if(!mak4_status_launch(_statusLaunches,_root,state,pid.intValue,^(int success){MAK4PanelHost *owner=weak;if(owner){[owner->_statusPending removeObject:pid];if(!success)[owner->_statusRebinds removeObjectForKey:pid];}})){[_statusPending removeObject:pid];[_statusRebinds removeObjectForKey:pid];}
 }
}
- (void)readTrayPixels {
 for(unsigned i=0;i<32 && MACH_PORT_VALID(_trayPixelPort);++i){
  pid_t pid=0;uint64_t identity=0;IOSurfaceRef surface=nullptr;
  mach_port_t control=MACH_PORT_NULL;
  kern_return_t result=mak4_status_receive_pixels(_trayPixelPort,0,&pid,&identity,&surface,&control);
  if(result==MACH_RCV_TIMED_OUT)break;
  if(result!=KERN_SUCCESS)continue;
  bool admitted=!control || mak4_status_host_accepts(_trayTransport,pid,control);
  bool known=false,drawn=false;
  for(NSDictionary *item in _traySurfaces[@(pid)])if([item[@"raster"] boolValue] && [item[@"window"] unsignedLongLongValue]==identity){known=true;drawn=drawnApplet(item)!=nil;break;}
  // Owner exit removes its surfaces, so its late frames are unknown here too.
  if(!admitted || !known){
   ++_trayPixelRejects;
   if(admitted && !known && control)mak4_status_host_retry(_trayTransport,pid,control,identity);
   if(MACH_PORT_VALID(control))mach_port_deallocate(mach_task_self(),control);
   CFRelease(surface);continue;
  }
  if(MACH_PORT_VALID(control))mach_port_deallocate(mach_task_self(),control);
  // A frame sent before the owner heard that the panel draws the item is neither kept nor shown.
  if(drawn){CFRelease(surface);continue;}
  if(!_trayPixels[@(pid)])_trayPixels[@(pid)]=[NSMutableDictionary new];
  _trayPixels[@(pid)][@(identity)]=(__bridge id)surface;
  for(NSPanel *window in _windows)for(NSView *view in [self compositionIn:window].subviews)
   if([view isKindOfClass:MAK4RemoteSurfaceView.class]){
    MAK4RemoteSurfaceView *remote=(MAK4RemoteSurfaceView *)view;
    if(remote.owner==pid && remote.sourceWindow==(NSInteger)identity)remote.pixels=(__bridge id)surface;
   }
  CFRelease(surface);
 }
}
- (void)startTrayPixels {
 NSString *name=remoteSurface::channel(@"org.mak4.panel.status-pixels");
 need(mak4_status_pixels_listen(name.UTF8String,&_trayPixelPort)==KERN_SUCCESS,"Cannot register status-pixel receiver");
 _trayPixelSource=dispatch_source_create(DISPATCH_SOURCE_TYPE_MACH_RECV,_trayPixelPort,0,dispatch_get_main_queue());
 need(_trayPixelSource,"Cannot create status-pixel event source");
 __weak MAK4PanelHost *weak=self;
 _trayTransport=mak4_status_host_start(remoteSurface::channel(@"org.mak4.panel.status-control").UTF8String,_trayPixelPort,^(pid_t pid,const char *port){
  MAK4PanelHost *host=weak;if(!host)return;
  [host->_trayPixels removeObjectForKey:@(pid)];
  host->_statusSent.erase(pid);[host->_sourceLayouts forgetPort:@(port)];
  [host watchOwner:pid];[host scheduleRevealMeasure];
 },^(pid_t pid,const char *verb,const char *argument){
  MAK4PanelHost *host=weak;if(!host)return;
  host->_receivingStatusCapability=YES;
  @try{
   if(!strcmp(verb,"retry")){
    host->_statusSent.erase(pid);[host->_sourceLayouts forgetPort:@(argument)];[host scheduleRevealMeasure];
   }
   if(!strcmp(verb,"status") && [@(argument) intValue]==pid)[host statusChanged:@(argument)];
   if(!strcmp(verb,"tray")){
    id data=remoteSurface::decode(@(argument));
    if([data isKindOfClass:NSDictionary.class] && [data[@"pid"] intValue]==pid)[host remoteChanged:@(argument) kind:@"tray"];
   }
  }@finally{host->_receivingStatusCapability=NO;}
 });
 need(_trayTransport,"Cannot register status-control receiver");
 dispatch_source_set_event_handler(_trayPixelSource,^{[weak readTrayPixels];});
 mach_port_t port=_trayPixelPort;
 dispatch_source_set_cancel_handler(_trayPixelSource,^{mak4_status_pixels_close(port);});
 dispatch_resume(_trayPixelSource);
 _trayPixelRetryObserver=[NSDistributedNotificationCenter.defaultCenter addObserverForName:remoteSurface::channel(@"org.mak4.panel.status-pixels-retry") object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *note){
  MAK4PanelHost *owner=weak;if(!owner || ![note.object isKindOfClass:NSString.class] || [note.object intValue]<=0)return;
  [owner readTrayPixels];
  [NSDistributedNotificationCenter.defaultCenter postNotificationName:remoteSurface::channel(@"org.mak4.panel.status-pixels-ready") object:note.object userInfo:nil deliverImmediately:YES];
 }];
}
- (void)repairDock:(NSRunningApplication *)app {
 if(!self.ownsSessionEndpoint || !_running)return;
 if(!app)app=[NSRunningApplication runningApplicationsWithBundleIdentifier:@"com.apple.dock"].firstObject;
 if(![app.bundleIdentifier isEqual:@"com.apple.dock"] || app.terminated || app.processIdentifier==_dockPid)return;
 pid_t pid=app.processIdentifier;
 mak4_dock_session_stop(_dockSession);_dockSession=nullptr;_dockReady=NO;_dockPid=pid;
 __weak MAK4PanelHost *weak=self;
 _dockWatch=mak4_owner_watch_update(_dockWatch,pid,^(const struct mak4_owner_watch *watch){
  MAK4PanelHost *owner=weak;if(!owner || owner->_dockWatch!=watch)return;
  mak4_owner_watch_stop(owner->_dockWatch);owner->_dockWatch=nullptr;
  mak4_dock_session_stop(owner->_dockSession);owner->_dockSession=nullptr;
  owner->_dockPid=0;owner->_dockReady=NO;[owner repairDock:nil];
 });
 _dockSession=mak4_dock_session_start(_root.fileSystemRepresentation,
  [NSTemporaryDirectory() stringByAppendingPathComponent:@"mak4"].fileSystemRepresentation,pid,^(int success){
   MAK4PanelHost *owner=weak;if(!owner || !owner->_running || owner->_dockPid!=pid)return;
   owner->_dockReady=success;owner->_overview.refresh();
   if(success){[owner publishFadeWindows];milestone("ready");mak4_panel_ready();[owner watchApplets];}
   else fprintf(stderr,"Panel: Dock %d retirement and fade setup failed\n",pid);
  });
}
- (void)observeValueForKeyPath:(NSString *)key ofObject:(id)object change:(NSDictionary *)change context:(void *)context {
 if(object==NSWorkspace.sharedWorkspace && [key isEqual:@"runningApplications"]){[self repairDock:nil];return;}
 [super observeValueForKeyPath:key ofObject:object change:change context:context];
}
// System applets the panel draws from state (tray-applets.c) follow their state.
static void appletsChanged(void *context){
 MAK4PanelHost *host=(__bridge MAK4PanelHost *)context;
 for(NSPanel *window in host->_windows)for(NSView *view in [host compositionIn:window].subviews)
  if([view isKindOfClass:MAK4RemoteSurfaceView.class] && ((MAK4RemoteSurfaceView *)view).applet)[(MAK4RemoteSurfaceView *)view drawApplet];
}
- (void)watchApplets {
 if(_watchingApplets || !_running)return;
 _watchingApplets=YES;
 tray_applets_watch([_root stringByAppendingPathComponent:@"assets/oxygen-tray"].fileSystemRepresentation,appletsChanged,(__bridge void *)self);
}
- (void)start {
 __weak MAK4PanelHost *weakApplets=self;
 if(self.ownsSessionEndpoint){_statusLaunches=mak4_status_launches_create();need(_statusLaunches,"Cannot create status-launch session");}
 milestone("start");if(self.ownsSessionEndpoint)[self startTrayPixels];milestone("tray pixels");
 // The applets' first reads (input source, now playing, audio) take 100-200 ms: they
 // start once the panel is ready, or after a second if it never reports ready.
 dispatch_after(dispatch_time(DISPATCH_TIME_NOW,NSEC_PER_SEC),dispatch_get_main_queue(),^{[weakApplets watchApplets];});
 _running=YES;
 if(self.ownsSessionEndpoint && !_watchingApplications){
  [NSWorkspace.sharedWorkspace addObserver:self forKeyPath:@"runningApplications" options:0 context:nullptr];
  _watchingApplications=YES;
 }
 milestone("applets");[self repairDock:nil];milestone("Dock session");
 __weak MAK4PanelHost *weak=self;
 _statusRegistrations.start(^{[weak statusItemsChanged];});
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
 milestone("visibility");_overview.start(^(bool active){
  MAK4PanelHost *owner=weak;if(!owner)return;
  if(active)for(NSPanel *window in owner->_windows)[[owner fallbackIn:window] cancelMenu];
  [NSDistributedNotificationCenter.defaultCenter postNotificationName:@"org.mak4.panel.overview" object:active?@"1":@"0" userInfo:nil deliverImmediately:YES];
  mak4_update_invalidate(&owner->_updates);[owner measure];[owner postSourceLayouts];
 });
 if(self.coordinatesStatus)_statusObserver=[NSDistributedNotificationCenter.defaultCenter addObserverForName:@"org.mak4.panel.status" object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *note){
  if([note.object isKindOfClass:NSString.class])[weak statusChanged:note.object];
 }];
 if(self.coordinatesStatus)_trayObserver=[NSDistributedNotificationCenter.defaultCenter addObserverForName:@"org.mak4.panel.tray-surfaces" object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *note){
  [weak remoteChanged:note.object kind:@"tray"];
 }];
 // WindowServer wakes the host on every changed reveal, so a fullscreen app without a
 // runtime reveals the panel too.
 _serverRevealWatched=notify_register_dispatch("org.mak4.panel.reveal",&_serverRevealToken,dispatch_get_main_queue(),^(int){
  MAK4PanelHost *owner=weak;if(!owner)return;
  ++owner->_serverReveals;[owner revealSpace:0];
 })==NOTIFY_STATUS_OK;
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
  // Owners observe the Space change themselves and republish what changed.
  owner->_spaceTopology=nativePresentation::managedDisplays();owner->_nativeReveals.clear();mak4_update_invalidate(&owner->_updates);owner->_appearanceSwitch=YES;[owner measure];
  [owner publishFadeWindows];
  [owner scheduleFrameRefreshWithCoverage:NO];
  for(NSPanel *window in owner->_windows)[[owner fallbackIn:window] cancelMenu];
 }]];
 [_workspaceObservers addObject:[workspace addObserverForName:NSWorkspaceDidLaunchApplicationNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *note){
  MAK4PanelHost *owner=weak;if(owner){owner->_overview.refresh();owner->_moves.watch(note.userInfo[NSWorkspaceApplicationKey]);[owner repairDock:note.userInfo[NSWorkspaceApplicationKey]];}
  [weak scheduleMeasure];
 }]];
 [_workspaceObservers addObject:[workspace addObserverForName:NSWorkspaceDidTerminateApplicationNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *note){
  [weak ownerExited:[note.userInfo[NSWorkspaceApplicationKey] processIdentifier]];
 }]];
 milestone("observers");_moves.start(^{[weak scheduleMeasure];});milestone("moves");
 [self seedFronts];milestone("fronts");
 _observers=[NSMutableArray new];
 [_observers addObject:[NSNotificationCenter.defaultCenter addObserverForName:NSApplicationDidChangeScreenParametersNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *){[weak buildWindows];}]];
 milestone("before windows");[self buildWindows];milestone("windows built");
 _nativeFrames.start(^(uint32_t type,uint32_t window){
  MAK4PanelHost *owner=weak;if(!owner || !owner->_running)return;
  if(type==0x32b){[owner scheduleFrameRefresh];return;}
  if(owner->_nativeFrames.coverageWindow(window)){
   if(type==0x324 || type==0x326 || type==0x330){++owner->_coverageNotices;[owner scheduleMeasure];}
   return;
  }
  if(type==0x324 || type==0x330)return;
  // Keep the existing injected-owner path. This listener supplies progress
  // only to apps that have no injected menu owner.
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
 if(self.ownsSessionEndpoint)mak4_minimize_publish_stop();
 _running=NO;
 auto launches=_statusLaunches;_statusLaunches=nullptr;mak4_status_launches_stop(launches);
 [_statusPending removeAllObjects];
 mak4_menu_query_stop(_fallbackQuery);_fallbackQuery=nullptr;_fallbackItems=nil;
 if(_watchingApplications){[NSWorkspace.sharedWorkspace removeObserver:self forKeyPath:@"runningApplications"];_watchingApplications=NO;}
 mak4_dock_session_stop(_dockSession);_dockSession=nullptr;
 mak4_owner_watch_stop(_dockWatch);_dockWatch=nullptr;_dockPid=0;_dockReady=NO;
 [_statusRebinds removeAllObjects];
 if(_watchingApplets){tray_applets_unwatch();_watchingApplets=NO;}
 for(NSValue *watch in _ownerExits.allValues)mak4_owner_watch_stop((struct mak4_owner_watch *)watch.pointerValue);
 [_ownerExits removeAllObjects];
 mak4_status_host_stop(_trayTransport);_trayTransport=nullptr;
 if(_trayPixelRetryObserver){[NSDistributedNotificationCenter.defaultCenter removeObserver:_trayPixelRetryObserver];_trayPixelRetryObserver=nil;}
 if(_trayPixelSource){dispatch_source_cancel(_trayPixelSource);_trayPixelSource=nil;}
 _trayPixelPort=MACH_PORT_NULL;
 [_trayPixels removeAllObjects];
 [self postSourceLayouts];
 _moves.stop();_docked=NO;menuSurface::docked=false;mak4_docking_clear(&_docking);
 _floatingAnimation={};menuSurface::floatingness=1;
 mak4_space_clear(&_spaceState);_frontsSent=nil;
 _nativeVisibility.stop();
 _statusRegistrations.stop();
 _nativeFrames.stop();mak4_update_cancel(&_updates);
 ++_generation;
 _overview.stop();
 [NSDistributedNotificationCenter.defaultCenter postNotificationName:@"org.mak4.panel.overview" object:@"0" userInfo:nil deliverImmediately:YES];
 if(_statusObserver)[NSDistributedNotificationCenter.defaultCenter removeObserver:_statusObserver];_statusObserver=nil;
 if(_trayObserver)[NSDistributedNotificationCenter.defaultCenter removeObserver:_trayObserver];_trayObserver=nil;
 [_traySurfaces removeAllObjects];
 [_sourceLayouts clear];
 [_fadeSources updateSurfaces:_traySurfaces];
 _trayLayout=nil;
 if(_serverRevealWatched)notify_cancel(_serverRevealToken);_serverRevealWatched=false;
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
 if(message==8)return mak4_minimize_targets((__bridge void *)host);
 if(message==7 && request){
  struct Mak4MenuWake wake;
  if(mak4_menu_signal_read(request,&wake) && wake.pid==NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier)[host revealSpace:wake.space];
  return nullptr;
 }
 if(message==6 && request){[host menuChanged:[[NSString alloc] initWithData:(__bridge NSData *)request encoding:NSUTF8StringEncoding]];return nullptr;}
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
 hostStarted=NSProcessInfo.processInfo.systemUptime;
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
 host.ownsSessionEndpoint=YES;milestone("configured");
 CFRunLoopSourceRef source=CFMessagePortCreateRunLoopSource(nullptr,port,0);
 CFRunLoopAddSource(CFRunLoopGetMain(),source,kCFRunLoopCommonModes);
 [host start];milestone("started");
 fprintf(stderr,"Oxygen integrated panel, build %s %s, %d pt body, %s desktop / attached fullscreen.\nStop with Ctrl-C (or SIGTERM).\n",__DATE__,__TIME__,config.thickness,config.floating?"floating":"attached");
 runUntilStopped(duration);
 [host stop];CFMessagePortInvalidate(port);CFRunLoopRemoveSource(CFRunLoopGetMain(),source,kCFRunLoopCommonModes);CFRelease(source);CFRelease(port);menuPanel::clear();return 0;
}
