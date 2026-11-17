// The panel content view (MAK4PanelPreview) the host places in each Space window: task,
// clock and menu/tray slot allocation, KDE sizes at 44/48/56 pt, the docking animation,
// model subscription and theme assets from outside the installation. Uses an unshown window
// and a fixture task model.
#import "../src/panel/preview.hpp"
#include "../src/menubar/surface-config.hpp"
#include "check.hpp"
#include <stdexcept>
@interface PreviewFixture : MAK4DockItems
@property(nonatomic,copy) NSArray *fixture;
@end
@implementation PreviewFixture
- (NSArray *)snapshot {return self.fixture;}
@end
static NSDictionary *item(NSString *url){return @{@"id":url,@"url":url,@"role":@"application",@"label":@"Fixture app",@"active":@YES,@"running":@YES};}
static void pump(BOOL (^ready)(void)){
 NSDate *end=[NSDate dateWithTimeIntervalSinceNow:3];
 while(!ready() && end.timeIntervalSinceNow>0)CFRunLoopRunInMode(kCFRunLoopDefaultMode,.01,true);
 if(!ready())throw std::runtime_error("panel preview did not publish its expected items");
}
static void drain(){
 __block BOOL done=NO;
 dispatch_async(dispatch_get_main_queue(),^{dispatch_async(dispatch_get_main_queue(),^{done=YES;});});
 pump(^BOOL{return done;});
}
static NSData *capture(NSView *view){NSBitmapImageRep *bitmap=[view bitmapImageRepForCachingDisplayInRect:view.bounds];[view cacheDisplayInRect:view.bounds toBitmapImageRep:bitmap];return [bitmap representationUsingType:NSBitmapImageFileTypePNG properties:@{}];}
int main(int argc,char **argv){@autoreleasepool{try{
 if(argc!=2)return 2;
 [NSApplication sharedApplication];[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
 __weak MAK4PanelPreview *weak=nil;
 @autoreleasepool {
 PreviewFixture *model=[PreviewFixture new];model.fixture=@[item(@"file:///Applications/PreviewFixture.app")];[model refresh];
 NSString *root=[NSString stringWithUTF8String:argv[1]];
 MAK4PanelPreview *view=[[MAK4PanelPreview alloc] initWithRoot:root model:model];
 NSWindow *window=[[NSWindow alloc] initWithContentRect:NSMakeRect(0,0,800,24) styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:YES];
 window.releasedWhenClosed=NO;window.contentView=view;[view layoutSubtreeIfNeeded];
 check::that(view.contentFits && view.taskApplet.taskButtons.count==1 && !window.visible,"Shared preview adopts a preloaded model without displaying a window");
 NSString *themeRoot=[NSTemporaryDirectory() stringByAppendingPathComponent:[@"mak4 alternate theme " stringByAppendingString:NSUUID.UUID.UUIDString]];
 NSFileManager *files=NSFileManager.defaultManager;
 [files createDirectoryAtPath:themeRoot withIntermediateDirectories:YES attributes:nil error:nil];
 @try {
  NSString *panel=[themeRoot stringByAppendingPathComponent:@"panel"],*tasks=[themeRoot stringByAppendingPathComponent:@"tasks"];
  check::that([files copyItemAtPath:[root stringByAppendingPathComponent:@"assets/panel"] toPath:panel error:nil] &&
        [files copyItemAtPath:[root stringByAppendingPathComponent:@"assets/tasks"] toPath:tasks error:nil],"Prepared an external theme bundle whose path contains spaces");
  view.surfaceConfiguration=@{@"panelAssets":panel,@"taskAssets":tasks};[view layoutSubtreeIfNeeded];
  check::that([view.taskApplet.assetsDirectory isEqual:tasks] && capture(view).length>0,"Custom panel and task assets render from outside the installation");
  bool rejected=false;
  try{view.surfaceConfiguration=@{@"panelAssets":[themeRoot stringByAppendingPathComponent:@"missing"]};}
  catch(const std::exception &){rejected=true;}
  check::that(rejected,"A missing selected theme reports failure instead of silently drawing Oxygen");
  view.surfaceConfiguration=@{};[view layoutSubtreeIfNeeded];
 }@finally{[files removeItemAtPath:themeRoot error:nil];}
 NSSize required=view.intrinsicContentSize;
 check::that(required.width>NSWidth(view.taskApplet.frame) && required.width<800 && required.height==24,"Intrinsic width includes real task/clock metrics and Oxygen insets");
 NSArray *children=view.accessibilityChildren;
 check::that(children.count==2 && [[children[1] accessibilityRole] isEqual:NSAccessibilityStaticTextRole] && [[children[1] accessibilityValue] length]>0,"Clock exposes readable static text without a press action");
 NSRect originalClock=[children[1] accessibilityFrame];NSPoint origin=window.frame.origin;[window setFrameOrigin:NSMakePoint(origin.x+30,origin.y+40)];
 NSRect shifted=[children[1] accessibilityFrame];
 check::that(NSMinX(shifted)==NSMinX(originalClock)+30 && NSMinY(shifted)==NSMinY(originalClock)+40,"Clock accessibility frame follows window movement without a layout pass");
 NSRect clock=[window convertRectFromScreen:[children[1] accessibilityFrame]];
 check::that(NSMaxX(view.taskApplet.frame)+4<=NSMinX(clock) && NSMaxX(clock)<=800,"Interactive clock and tasks occupy disjoint allocator slots");
 view.renderingScale=2;[view layoutSubtreeIfNeeded];
 check::that(view.taskApplet.renderingScale==2,"Forced offscreen resolution reaches both panel and task artwork");
 check::that([view.taskApplet.taskButtons[0] acceptsFirstMouse:nil],"Nonactivating task buttons accept the first mouse click");
 NSData *pixels=capture(view);check::that(pixels.length>0 && [pixels isEqual:capture(view)],"Shared view renders stable cached Oxygen pixels");
 [window setContentSize:NSMakeSize(required.width,24)];[view layoutSubtreeIfNeeded];
 check::that(view.contentFits && view.intrinsicContentSize.width==required.width,"Offscreen export's intrinsic width fits the interactive composition exactly");
 [window setContentSize:NSMakeSize(20,24)];[view layoutSubtreeIfNeeded];
 check::that(!view.contentFits && !view.taskApplet.superview && view.accessibilityChildren.count==0,"Overflow hides non-fitting controls from drawing and AX without overlap");
 [window setContentSize:NSMakeSize(800,48)];[view layoutSubtreeIfNeeded];
 check::that(view.contentFits && view.taskApplet.superview && NSHeight(view.taskApplet.frame)>24 && capture(view).length>0,"Thick layout restores controls and shared stacked clock rendering");
 [window setContentSize:NSMakeSize(800,44)];[view layoutSubtreeIfNeeded];
 NSRect taskIcon=[[view.taskApplet.taskButtons.firstObject valueForKey:@"iconRect"] rectValue];
 check::that(NSHeight(view.tasksFrame)==44 && NSMinY(view.tasksFrame)==0 && taskIcon.size.width==32,
       "CanFillArea gives a 44 pt panel full-height task hitboxes, edge glows and 32 pt icons");
 view.surfaceConfiguration=@{@"floating":@YES};[window setContentSize:NSMakeSize(800,72)];[view layoutSubtreeIfNeeded];
 taskIcon=[[view.taskApplet.taskButtons.firstObject valueForKey:@"iconRect"] rectValue];
 check::that(NSHeight(view.tasksFrame)==56 && NSMinY(view.tasksFrame)==8 && taskIcon.size.width==48,
       "Floating 56 pt body keeps 8 pt gaps and paints 48 pt application icons");
 NSSize floatingRequired=view.intrinsicContentSize;
 for(int gap: {8,7,4,1,0,2,6,8}){
  view.surfaceConfiguration=@{@"floating":@YES,@"floatingness":@(gap/8.0)};
  [window setContentSize:NSMakeSize(800,56+2*gap)];[view layoutSubtreeIfNeeded];
  NSRect clockFrame=[window convertRectFromScreen:[view.accessibilityChildren[1] accessibilityFrame]];
  auto config=menuSurface::panelConfig(view.surfaceConfiguration);config.thickness=56;
  auto geometry=mak4_panel_layout(config,{0,0,800,900},0,{6,6,6,6},0);
  check::that(NSMinY(clockFrame)==geometry.content.bottom && NSHeight(clockFrame)==56-12 && NSHeight(view.tasksFrame)==56,
        "Clock drawing and accessibility follow animated padding at constant content height in both directions");
 }
 [window setContentSize:NSMakeSize(floatingRequired.width-8,72)];[view layoutSubtreeIfNeeded];
 taskIcon=[[view.taskApplet.taskButtons.firstObject valueForKey:@"iconRect"] rectValue];
 check::that(view.contentFits && view.taskApplet.superview && taskIcon.size.width==48,
       "Task Manager uses its upstream flexible width before hiding controls, retaining a 48 pt icon");
 view.surfaceConfiguration=@{@"floating":@NO};[window setContentSize:NSMakeSize(800,48)];[view layoutSubtreeIfNeeded];
 view.drawsChrome=NO;view.menuEnd=180;view.statusStart=650;[view layoutSubtreeIfNeeded];
 NSRect integratedTasks=view.tasksFrame;NSData *transparent=capture(view);
 view.drawsBackground=YES;[view layoutSubtreeIfNeeded];NSData *thick=capture(view);
 check::that(view.contentFits && NSEqualRects(integratedTasks,view.tasksFrame) && NSMinX(view.tasksFrame)<184 && view.menuStart>=NSMaxX(view.tasksFrame)+4 && view.menuStart+180<=650,
       "Thick host background preserves measured menu/task/status allocation");
 check::that(view.accessibilityChildren.count==1 && !view.drawsChrome && view.drawsBackground,
       "Thick host exposes tasks without adding a duplicate native-slot clock");
 check::that(thick.length>0 && ![thick isEqual:transparent] && [thick isEqual:capture(view)],
       "Thick integrated host draws stable Oxygen pixels independently of its clock");
 view.drawsBackground=NO;[view layoutSubtreeIfNeeded];
 check::that([transparent isEqual:capture(view)],"Disabling host background clears cached artwork exactly");
 for(NSValue *display in @[[NSValue valueWithRect:NSMakeRect(0,0,1440,900)],[NSValue valueWithRect:NSMakeRect(-1920,-180,1920,1080)]]){
  NSRect screen=display.rectValue;
  auto surface=menuSurface::surface(@{@"thickness":@48},screen);
  check::that(NSMaxY(surface.window)==NSMaxY(screen) && NSHeight(surface.window)==48 && NSMinX(surface.window)==NSMinX(screen) && NSWidth(surface.window)==NSWidth(screen) && surface.borders==MAK4_PANEL_BOTTOM,
        "Thick attached placement uses the display top and only the desktop-facing Oxygen border");
 }
 view.menuEnd=0;view.statusStart=0;view.drawsChrome=YES;[view layoutSubtreeIfNeeded];
 [view start];[view start];
 check::that(view.taskApplet.taskButtons.count==1,"Repeated preview start keeps one visible task");
 model.fixture=@[item(@"file:///Applications/OtherFixture.app")];
 [NSWorkspace.sharedWorkspace.notificationCenter postNotificationName:NSWorkspaceDidLaunchApplicationNotification object:nil];
 pump(^BOOL{return [view.taskApplet.items isEqual:model.fixture];});[view layoutSubtreeIfNeeded];
 check::that([view.taskApplet.items isEqual:model.fixture] && view.taskApplet.taskButtons.count==1,"Running preview publishes the exact application snapshot");
 [view stop];[view stop];NSArray *stopped=[view.taskApplet.items copy];
 model.fixture=@[item(@"file:///Applications/StoppedFixture.app")];
 [NSWorkspace.sharedWorkspace.notificationCenter postNotificationName:NSWorkspaceDidLaunchApplicationNotification object:nil];drain();
 check::that([view.taskApplet.items isEqual:stopped],"Stopped preview rejects later application snapshots");
 weak=view;window.contentView=nil;view=nil;[window close];
 }
 check::that(weak==nil,"Stopped preview releases its view and clock observers without retention");
 return check::finish("Panel content view");
}catch(const std::exception &error){fprintf(stderr,"%s\n",error.what());return 1;}}}
