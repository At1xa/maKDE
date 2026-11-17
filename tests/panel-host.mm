// The real panel host on the current ordinary desktop, without injecting any application:
// one window per Space, shared body coordinates through docking, the 50 ms
// layout limit, fade ownership, a task context menu and Mission Control (opened and closed).
#import "../src/panel/panel-host.mm"
#include "check.hpp"
@interface UpdateScheduleFixture : MAK4PanelHost
@end
@implementation UpdateScheduleFixture
- (void)buildWindows {}
- (void)layoutPanels {}
- (void)postStatusLayout {}
- (void)updateFallback:(pid_t)pid {(void)pid;}
@end
@interface StatusStartupFixture : MAK4PanelHost
@property unsigned completions;
@end
@implementation StatusStartupFixture
- (void)statusItemsChanged {++_completions;}
@end
static void pump(double seconds){
 NSDate *deadline=[NSDate dateWithTimeIntervalSinceNow:seconds];
 while(deadline.timeIntervalSinceNow>0){
  NSEvent *event=[NSApp nextEventMatchingMask:NSEventMaskAny untilDate:[NSDate dateWithTimeIntervalSinceNow:std::min(.01,deadline.timeIntervalSinceNow)] inMode:NSDefaultRunLoopMode dequeue:YES];
  if(event)[NSApp sendEvent:event];
  [NSApp updateWindows];
 }
}
static int dockingState(NSString *root){
 MAK4PanelHost *host=[[MAK4PanelHost alloc] initWithRoot:root configuration:@{@"integrated":@YES,@"floating":@YES}];
 [host adoptDesktop:std::string("desktop-a")];
 [host setTouching:true];
 check::that([[host valueForKey:@"docked"] boolValue],"A touching window docks its desktop");
 [host adoptDesktop:std::string()];
 [host updateTouching:@[]];[host setTouching:false];
 [host adoptDesktop:std::string("desktop-a")];
 check::that([[host valueForKey:@"docked"] boolValue] && menuSurface::floatingness==0,
             "Returning from fullscreen restores the docked pose immediately");
 [host adoptDesktop:std::string("desktop-b")];
 check::that(![[host valueForKey:@"docked"] boolValue] && menuSurface::floatingness==1,
             "A different desktop keeps its independent floating pose");
 [host adoptDesktop:std::string("desktop-a")];
 check::that([[host valueForKey:@"docked"] boolValue] && menuSurface::floatingness==0,
             "Switching desktops preserves the saved docked pose");
 [host setTouching:false];
 check::that(![[host valueForKey:@"docked"] boolValue],"Coverage changes apply without waiting for a timer");
 [host setTouching:true];
 [host adoptDesktop:std::string()];
 [host setTouching:false];
 check::that(![[host valueForKey:@"docked"] boolValue],
             "Fullscreen has no desktop coverage state");
 [host adoptDesktop:std::string("desktop-a")];
 check::that([[host valueForKey:@"docked"] boolValue] && menuSurface::floatingness==0,
             "Fullscreen coverage cannot overwrite the saved desktop pose");
 [host setValue:@YES forKey:@"appearanceSwitch"];
 [host setTouching:false];
 struct mak4_panel_motion motion;
 [[host valueForKey:@"floatingAnimation"] getValue:&motion size:sizeof(motion)];
 check::that(motion.from==1 && motion.target==1 && !mak4_panel_motion_active(motion,CACurrentMediaTime()),
             "Destination coverage settles the floating pose before its first layout");
 return check::finish("Panel docking state");
}
static int updateSchedule(NSString *root){
 UpdateScheduleFixture *host=[[UpdateScheduleFixture alloc] initWithRoot:root configuration:@{@"panelCovered":@NO}];
 host.coordinatesStatus=NO;[host setValue:@YES forKey:@"running"];
 [host scheduleMeasure];[host scheduleFrameRefreshWithCoverage:NO];pump(.04);
 check::that([[host valueForKey:@"snapshots"] unsignedLongValue]==1,"Measure before frame refresh consumes coverage only once");
 [host scheduleFrameRefresh];[host scheduleMeasure];pump(.04);
 check::that([[host valueForKey:@"snapshots"] unsignedLongValue]==2,"Frame refresh before measure consumes coverage only once");
 [host scheduleMeasure];[host measure];
 [host scheduleFrameRefreshWithCoverage:NO];pump(.04);
 check::that([[host valueForKey:@"snapshots"] unsignedLongValue]==3,"A synchronous Space measurement survives the later frame refresh");
 [host scheduleFrameRefreshWithCoverage:NO];[host scheduleFrameRefresh];pump(.04);
 check::that([[host valueForKey:@"snapshots"] unsignedLongValue]==4,"A new window invalidates coverage even with a refresh already queued");
 [host setValue:@NO forKey:@"running"];
 return check::finish("Panel update scheduling");
}
static int ownerWatch(NSString *root){
 __weak MAK4PanelHost *released=nil;
 @autoreleasepool{
  MAK4PanelHost *host=[[MAK4PanelHost alloc] initWithRoot:root configuration:@{}];
  released=host;
  [host watchOwner:getpid()];
  NSDictionary *watches=[host valueForKey:@"ownerExits"];
  NSValue *token=watches[@(getpid())];
  bool same=token.pointerValue!=nullptr;
  for(unsigned i=0;i<1000;++i){[host watchOwner:getpid()];same&=watches[@(getpid())]==token;}
  check::that(same && watches.count==1,"Host announcements retain one watcher and one token for an unchanged process");
  NSMutableDictionary *rebinds=[host valueForKey:@"statusRebinds"];
  rebinds[@(getpid())]=@123;
  [host statusChanged:[NSString stringWithFormat:@"%d -1",getpid()]];
  check::that(rebinds.count==0 && watches.count==0,"Retired status owners release rebind state and their exit watcher");
  [host statusChanged:[NSString stringWithFormat:@"%d 0",getpid()]];
  check::that(watches.count==1,"A retired owner can announce a new item and receive a fresh watcher");
  [host statusChanged:[NSString stringWithFormat:@"%d -1",getpid()]];
 }
 @autoreleasepool{
  // An owner that publishes and exits, with no width or retirement notice of its own.
  UpdateScheduleFixture *host=[[UpdateScheduleFixture alloc] initWithRoot:root configuration:@{}];
  NSTask *transient=[NSTask launchedTaskWithLaunchPath:@"/bin/sleep" arguments:@[@"0.2"]];
  pid_t gone=transient.processIdentifier;
  host.coordinatesStatus=YES;
  [host remoteChanged:mak4_remote_encode(@{@"pid":@(gone),@"surfaces":@[@{@"window":@125,@"context":@0,@"x":@-32,@"y":@0,@"width":@32,@"height":@48}]}) kind:@"tray"];
  [host remoteChanged:mak4_remote_encode(@{@"pid":@(gone),@"end":@100,@"surfaces":@[]}) kind:@"menu"];
  NSDictionary *tray=[host valueForKey:@"traySurfaces"],*menus=[host valueForKey:@"menuSurfaces"],*watches=[host valueForKey:@"ownerExits"];
  check::that(tray[@(gone)] && menus[@(gone)] && watches[@(gone)],"A publishing owner's tray and menu content is held and watched");
  [transient waitUntilExit];
  for(int i=0;i<100 && (tray[@(gone)] || menus[@(gone)]);++i)pump(.02);
  check::that(!tray[@(gone)] && !menus[@(gone)] && !watches[@(gone)],"An owner's tray and menu content leaves with its process");
  host.coordinatesStatus=NO;
 }
 pump(.04);
 check::that(released==nil,"Exit watcher callbacks do not retain the host after teardown");
 @autoreleasepool{
  MAK4PanelHost *host=[[MAK4PanelHost alloc] initWithRoot:root configuration:@{}];
  auto events=mak4_window_events_start(^(uint32_t type,uint32_t window){(void)type;(void)window;});
  Ivar field=class_getInstanceVariable(MAK4PanelHost.class,"_windowEvents");
  check::that(events && field,"Coverage watcher can belong to an unstarted host");
  if(events && field)memcpy((char *)(__bridge void *)host+ivar_getOffset(field),&events,sizeof events);
  else mak4_window_events_stop(events);
 }
 auto events=mak4_window_events_start(^(uint32_t type,uint32_t window){(void)type;(void)window;});
 check::that(events!=nullptr,"Host deallocation releases coverage subscriptions without an explicit stop");
 mak4_window_events_stop(events);
 return check::finish("Panel owner watcher");
}
static int statusStartup(NSString *root){
 for(unsigned mode=0;mode<2;mode++){
  pid_t controller=fork();
  check::that(controller>=0,"Startup controller fixture starts");
  if(controller<0)return check::finish("Panel initial status setup");
  if(!controller){for(;;)pause();}
  NSString *token=[NSString stringWithFormat:@"%d.%llu",controller,(unsigned long long)mak4_status_owner_birth(controller)];
  setenv("MAK4_STATUS_SETUP",token.UTF8String,1);
  StatusStartupFixture *host=[[StatusStartupFixture alloc] initWithRoot:root configuration:@{}];
  [host beginStatusStartup];pump(.02);
  check::that(host.completions==0,"Initial controller owns discovery before completion");
  if(!mode){
   NSString *notice=[@"org.mak4.panel.status-setup." stringByAppendingString:token];
   notify_post(notice.UTF8String);pump(.05);
   check::that(host.completions==1,"Setup completion resumes deferred discovery");
   notify_post(notice.UTF8String);pump(.02);
   check::that(host.completions==1,"Repeated completion does not rediscover owners");
  }
  kill(controller,SIGTERM);waitpid(controller,nullptr,0);pump(.05);
  check::that(host.completions==1,mode?"Controller exit resumes deferred discovery":"Controller exit after completion does not rediscover owners");
  [host stop];
 }
 unsetenv("MAK4_STATUS_SETUP");
 return check::finish("Panel initial status setup");
}
int main(int argc,char **argv){@autoreleasepool{
 if(argc!=3)return 2;
 [NSApplication sharedApplication];[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
 if(!strcmp(argv[2],"--docking-state-only"))return dockingState(@(argv[1]));
 if(!strcmp(argv[2],"--owner-watch-only"))return ownerWatch(@(argv[1]));
 if(!strcmp(argv[2],"--update-schedule-only"))return updateSchedule(@(argv[1]));
 if(!strcmp(argv[2],"--status-startup-only"))return statusStartup(@(argv[1]));
 return 2;
}}
