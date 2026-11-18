// Task Manager applet (src/panel/task-applet.m): Oxygen task frames and KDE task/badge
// geometry as arithmetic, then buttons, actions, accessibility and the shared model on an
// unshown window with a fixture model.
#import "../src/panel/task-applet.h"
#include "../src/dock/frame.hpp"
#include "../src/panel/icon-highlight.h"
#include "../src/panel/task-geometry.h"
#include "../src/panel/task-image.h"
#include "../src/panel/task-badge.h"
#include "../src/panel/badge-text.h"
#include "check.hpp"
static NSDictionary *item(NSString *identity,bool running,bool active){return @{@"id":identity,@"url":identity,@"label":identity,@"role":@"application",@"running":@(running),@"active":@(active)};}
@interface AppletFixtureModel : MAK4DockItems
@property(nonatomic,copy) NSArray *fixture;
@property(nonatomic) MAK4DockAction lastAction;
@property(nonatomic,copy) NSString *lastTarget;
@end
@implementation AppletFixtureModel
- (NSArray *)snapshot {return self.fixture;}
- (void)performAction:(MAK4DockAction)action item:(NSString *)identity completion:(void (^)(NSError *))completion {self.lastAction=action;self.lastTarget=identity;completion(nil);}
@end
static void mouseClick(NSButton *button,NSEventModifierFlags flags){
 NSPoint point=[button convertPoint:NSMakePoint(NSMidX(button.bounds),NSMidY(button.bounds)) toView:nil];
 NSEvent *down=[NSEvent mouseEventWithType:NSEventTypeLeftMouseDown location:point modifierFlags:flags timestamp:NSProcessInfo.processInfo.systemUptime windowNumber:button.window.windowNumber context:nil eventNumber:1 clickCount:1 pressure:1];
 NSEvent *up=[NSEvent mouseEventWithType:NSEventTypeLeftMouseUp location:point modifierFlags:flags timestamp:down.timestamp+0.01 windowNumber:button.window.windowNumber context:nil eventNumber:2 clickCount:1 pressure:0];
 [NSApp postEvent:up atStart:YES];[button mouseDown:down];
}
static void pump(){
 __block BOOL drained=NO;
 CFAbsoluteTime deadline=CFAbsoluteTimeGetCurrent()+2;
 dispatch_async(dispatch_get_main_queue(),^{drained=YES;});
 while(!drained && CFAbsoluteTimeGetCurrent()<deadline)
  CFRunLoopRunInMode(kCFRunLoopDefaultMode,.01,false);
 if(!drained)throw std::runtime_error("Task fixture main queue did not drain");
}
int main(int argc,char **argv){@autoreleasepool{try{
 if(argc!=2)return 2;
 [NSApplication sharedApplication];[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
 NSString *directory=[NSString stringWithUTF8String:argv[1]];
 auto theme=mak4_task_art_open(argv[1]);
 auto sharedTheme=mak4_task_art_open(argv[1]);
 check::that(theme==sharedTheme,"Displays share one artwork entry for an asset directory");
 mak4_task_art_close(sharedTheme);
 check::that(std::string(mak4_task_art_prefix(theme,true,MAK4_TASK_FOCUS,false))=="north-focus" && std::string(mak4_task_art_prefix(theme,false,MAK4_TASK_FOCUS,false))=="focus","Directional task frames use KDE's fallback order");
 check::that(std::string(mak4_task_art_prefix(theme,true,MAK4_TASK_FOCUS,true))=="north-hover" && std::string(mak4_task_art_prefix(theme,true,MAK4_TASK_LAUNCHER,true)).empty(),"Hover prefixes fall back to Oxygen's supplied artwork");
 check::that(mak4_task_art_image(theme,true,MAK4_TASK_LAUNCHER,false,28,24,2)==nullptr,"Idle launcher has no invented frame");
 bool geometry=true,visible=true;
 for(bool top:{false,true})for(auto state:{MAK4_TASK_NORMAL,MAK4_TASK_FOCUS,MAK4_TASK_MINIMIZED,MAK4_TASK_ATTENTION})for(double height:{24.,48.})for(double scale:{1.,2.}){
  oxygenPanel::Owned<CGImageRef,CGImageRelease> image(mak4_task_art_image(theme,top,state,false,height+4,height,scale));
  geometry&=CGImageGetWidth(image)==size_t((height+4)*scale) && CGImageGetHeight(image)==size_t(height*scale);
  auto pixels=imagePixels(image);bool alpha=false;for(size_t i=3;i<pixels.size();i+=4)alpha|=pixels[i]!=0;visible&=alpha;
 }
 check::that(geometry && visible,"All Oxygen task states render at 24/48 points and 1x/2x");
 auto a=mak4_task_art_image(theme,true,MAK4_TASK_FOCUS,false,28,24,2),b=mak4_task_art_image(theme,true,MAK4_TASK_FOCUS,false,28,24,2);
 check::that(a==b && mak4_task_art_cached(theme)<=32,"Repeated frame requests reuse a bounded immutable cache");CGImageRelease(a);CGImageRelease(b);
 mak4_task_art_clear(theme);
 auto cold=mak4_task_art_image(theme,true,MAK4_TASK_FOCUS,false,28,24,2);
 auto hot=mak4_task_art_image(theme,true,MAK4_TASK_FOCUS,false,29,24,2);
 bool retained=true;
 for(int width=30;width<62;++width){
  auto frame=mak4_task_art_image(theme,true,MAK4_TASK_FOCUS,false,width,24,2);CGImageRelease(frame);
  frame=mak4_task_art_image(theme,true,MAK4_TASK_FOCUS,false,29,24,2);
  retained&=frame==hot;CGImageRelease(frame);
 }
 check::that(retained,"Frequently used task frame survives cache pressure");
 auto replaced=mak4_task_art_image(theme,true,MAK4_TASK_FOCUS,false,28,24,2);
 check::that(replaced!=cold && mak4_task_art_cached(theme)==32,"Cache evicts an unused frame while retaining its 32-frame bound");
 CGImageRelease(replaced);CGImageRelease(cold);CGImageRelease(hot);
 auto margins=mak4_task_art_margins(theme,true);auto icon=mak4_task_icon(28,24,28,{margins.left,margins.top,margins.right,margins.bottom},1);
 check::that(fabs((icon.x+icon.size/2)-14)<1e-9 && icon.size>0 && icon.y>=0 && icon.y+icon.size<=24,"KDE task margins keep icons centered inside the applet");
 check::that(mak4_task_rounded_icon_size(15)==15 && mak4_task_rounded_icon_size(18)==16 && mak4_task_rounded_icon_size(31)==22 && mak4_task_rounded_icon_size(47)==32 && mak4_task_rounded_icon_size(63)==48 && mak4_task_rounded_icon_size(70)==70,"Painted icon sizes follow Kirigami roundedIconSize");
 auto thin=mak4_task_icon(24,22,24,{2,3.01361,2,1},2);
 check::that(thin.size==16 && thin.x==4 && fabs(thin.y-(3.01361+(22-3.01361-1-16)/2))<1e-9,"Kirigami centres the rounded icon inside Task.qml's icon box");
 auto wide=mak4_task_icon(28,24,24,{4,0,4,0},2);
 check::that(wide.size==16,"Task.qml standalone state subtracts horizontal frame margins before rounding");
 auto badgeBox=mak4_task_icon_box(48,48,48,{4,4,4,4});auto badgeIcon=mak4_task_icon(48,48,48,{4,4,4,4},1);
 auto placed=mak4_task_badge_geometry(badgeBox,mak4_task_badge_height(badgeIcon),mak4_task_badge_width(mak4_task_badge_height(badgeIcon),5));
 check::that(badgeIcon.size==32 && mak4_task_badge_height(badgeIcon)==14 && placed.badge.x+placed.badge.width==badgeBox.x+badgeBox.width && placed.badge.y==badgeBox.y+2
  && placed.mask.x==placed.badge.x-2 && placed.mask.y==badgeBox.y && placed.mask.width==placed.badge.width+4 && placed.mask.height==18,"Badge geometry follows TaskBadgeOverlay.qml (right edge, offset, grown mask)");
 check::that(mak4_task_badge_width(14,5)==14 && mak4_task_badge_width(14,30)==34 && !mak4_task_badge_visible({0,0,20,15}),"Badge width follows Badge.qml implicitWidth; tiny icon boxes show no badge");
 auto badgeText=[](NSString *label){struct mak4_badge_text cache{};CFStringRef text=mak4_badge_text(&cache,(__bridge CFStringRef)label,NULL);NSString *result=text?[(__bridge NSString *)text copy]:nil;mak4_badge_text_clear(&cache);return result;};
 check::that([badgeText(@"7") isEqual:@"7"] && [badgeText(@"10000") isEqual:@"9,999+"] && [badgeText(@"-2") isEqual:@"—"] && [badgeText(@"•") isEqual:@"•"] && !badgeText(@"") && !badgeText(nil),"Badge text uses Badge.qml number rules and keeps macOS text labels");
 auto colors=mak4_badge_colors([directory.stringByDeletingLastPathComponent stringByAppendingPathComponent:@"tray/colors"].fileSystemRepresentation);
 check::that(colors.background[0]==0 && fabs(colors.highlight[2]-233/255.)<1e-9 && fabs(colors.text[0]-230/255.)<1e-9,"Badge colours come from the Oxygen Plasma theme");
 uint8_t px[8]={128,128,128,255, 64,0,0,128};uint8_t same[8];memcpy(same,px,8);
 mak4_icon_highlight(same,2,0);check::that(!memcmp(same,px,8),"Zero highlight amount is the shader identity");
 mak4_icon_highlight(px,2,0.7);
 check::that(px[0]==(uint8_t)lround(pow(128/255.,1/1.9)*255) && px[3]==255 && px[7]==128 && px[4]==(uint8_t)lround(pow(64/255.,1/(2*std::max(.25,.7*128/255.)+.5))*255),"Hover highlight matches Kirigami icon.frag per-pixel gamma");
 AppletFixtureModel *actions=[AppletFixtureModel new];
 MAK4TaskApplet *view=[[MAK4TaskApplet alloc] initWithAssets:directory model:actions];
 NSDictionary *first=item(@"file:///Applications/First.app",true,true),*second=item(@"file:///Applications/Second.app",false,false);
 view.items=@[first,second];view.frame=NSMakeRect(0,0,56,24);
 NSWindow *window=[[NSWindow alloc] initWithContentRect:view.frame styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:YES];window.releasedWhenClosed=NO;window.contentView=view;
 [view layoutSubtreeIfNeeded];
 check::that(view.taskButtons.count==2 && !window.visible && !window.keyWindow,"Applet builds offscreen without taking focus");
 NSButton *firstButton=view.taskButtons[0],*secondButton=view.taskButtons[1];
 NSMutableDictionary *finder=[first mutableCopy];finder[@"bundleIdentifier"]=@"com.apple.finder";
 view.items=@[finder,second];
 for(int height:{24,32,44,48,56,64,96,128,256})for(int scale:{1,2}){
  view.renderingScale=scale;view.frame=NSMakeRect(0,0,600,height);[view layoutSubtreeIfNeeded];
  NSRect finderRect=[[view.taskButtons[0] valueForKey:@"iconRect"] rectValue];
  NSRect appRect=[[view.taskButtons[1] valueForKey:@"iconRect"] rectValue];
  check::that(NSEqualSizes(finderRect.size,appRect.size) && NSMinY(finderRect)==NSMinY(appRect),
              "Finder and application icons share size and vertical geometry at every panel size and scale");
  double slot=NSWidth([view.taskButtons[0] frame]);
  check::that(slot>=mak4_task_launcher_width(height,view.launcherInset) && slot<NSWidth([view.taskButtons[1] frame]),"The launcher slot is the Kickoff width, not a task width");
  check::that(NSMinX([view.taskButtons[1] frame])==slot+MAK4_TASK_APPLET_SPACING,
              "The launcher keeps its Kickoff slot width before the first task");
  check::that(NSMinX(finderRect)>=0 && NSMaxX(finderRect)<=slot,"The Finder icon stays inside its launcher slot");
 }
 view.items=@[first,second];view.frame=NSMakeRect(0,0,56,24);[view layoutSubtreeIfNeeded];
 NSMutableDictionary *grouped=[second mutableCopy];grouped[@"pids"]=@[@41,@42];
 view.activePID=@42;view.items=@[first,grouped];[view layoutSubtreeIfNeeded];
 check::that(!firstButton.accessibilitySelected && secondButton.accessibilitySelected,"Space front selects a grouped task before Workspace activation");
 NSMutableDictionary *changedGroup=[grouped mutableCopy];changedGroup[@"badge"]=@"2";
 view.items=@[first,changedGroup];
 check::that(secondButton.accessibilitySelected,"Workspace model updates preserve the Space front");
 MAK4TaskApplet *otherSpace=[[MAK4TaskApplet alloc] initWithAssets:directory model:actions];
 otherSpace.items=view.items;otherSpace.activePID=@0;
 check::that(!otherSpace.taskButtons[1].accessibilitySelected && secondButton.accessibilitySelected,
             "Panels sharing a model retain independent Space selections");
 view.activePID=@0;[view layoutSubtreeIfNeeded];
 check::that(!firstButton.accessibilitySelected && !secondButton.accessibilitySelected,"An empty Space front clears task selection");
 view.activePID=nil;view.items=@[first,second];[view layoutSubtreeIfNeeded];
 check::that(firstButton.accessibilitySelected && !secondButton.accessibilitySelected,"Standalone tasks follow Workspace when the override is cleared");
 actions.fixture=view.items;[actions refresh];
 NSMenu *(^context)(void)=[secondButton valueForKey:@"contextMenu"];
 NSMenu *menu=context?context():nil;
 NSMenu *options=[menu itemWithTitle:@"Options"].submenu;NSInteger reveal=[options indexOfItemWithTitle:@"Show in Finder"];
 check::that(options && reveal>=0 && [options itemWithTitle:@"Keep in Panel"] && [options itemWithTitle:@"Open at Login"] &&
     [menu.itemArray.lastObject.title isEqual:@"Open"] && ![menu itemWithTitle:@"Quit"],"A task that is not running offers the Dock's options and Open");
 [options performActionForItemAtIndex:reveal];
 check::that(actions.lastAction==MAK4DockActionReveal && [actions.lastTarget isEqual:second[@"id"]],"Context reveal dispatches through the exact task model identity");
 actions.fixture=@[first];[actions refresh];actions.lastTarget=nil;[menu performActionForItemAtIndex:menu.numberOfItems-1];
 check::that(!actions.lastTarget && !context(),"Stale context menus cannot act on a removed target");
 actions.fixture=view.items;[actions refresh];
 check::that([firstButton.accessibilityLabel isEqual:first[@"label"]] && firstButton.isAccessibilitySelected,"Task buttons expose native accessibility labels and selection");
 __block NSString *opened=nil;view.activateItem=^(NSString *identity){opened=identity;};
 [secondButton performClick:nil];check::that([opened isEqual:second[@"id"]],"Control activation routes the item's stable identity");
 opened=nil;BOOL pressed=[firstButton accessibilityPerformPress];
 check::that(pressed && [opened isEqual:first[@"id"]],"Accessibility press reaches the same native activation path");
 mouseClick(secondButton,NSEventModifierFlagCommand);
 check::that(actions.lastAction==MAK4DockActionReveal && [actions.lastTarget isEqual:second[@"id"]],"Command-click reveals the exact task through the model");
 actions.lastTarget=nil;opened=nil;[secondButton accessibilityPerformPress];
 check::that(!actions.lastTarget && [opened isEqual:second[@"id"]],"AX press after Command-click performs ordinary activation");
 actions.lastTarget=nil;opened=nil;[secondButton performClick:nil];
 check::that(!actions.lastTarget && [opened isEqual:second[@"id"]],"Programmatic click cannot reuse mouse modifiers");
 actions.lastTarget=nil;opened=nil;mouseClick(secondButton,0);
 check::that(!actions.lastTarget && [opened isEqual:second[@"id"]],"Unmodified mouse click keeps the primary activation path");
 view.items=@[second,first];[view layoutSubtreeIfNeeded];
 check::that(view.taskButtons[0]==secondButton && view.taskButtons[1]==firstButton && [view.accessibilityChildren isEqual:view.taskButtons],"Reordering preserves button and AX identity while updating traversal order");
 check::that(NSMinX(firstButton.frame)>NSMinX(secondButton.frame),"Reordered task geometry matches the model");
 opened=nil;[firstButton performClick:nil];check::that([opened isEqual:first[@"id"]],"Reordering cannot redirect an existing button to another app");
 view.frame=NSMakeRect(0,0,104,48);[view layoutSubtreeIfNeeded];
 view.items=@[second];[view layoutSubtreeIfNeeded];check::that(view.taskButtons.count==1 && firstButton.superview==nil,"Terminated/removed tasks release their view and icon slot");
 opened=nil;check::that(![firstButton accessibilityPerformPress] && !opened,"Retained removed AX buttons cannot activate a stale target");
 view.frame=NSMakeRect(0,0,52,48);[view layoutSubtreeIfNeeded];
 check::that(view.intrinsicContentSize.width==52 && NSHeight(secondButton.frame)==48,"Thick panels resolve task geometry from their actual height");
 AppletFixtureModel *shared=[AppletFixtureModel new];shared.fixture=@[first];
 MAK4TaskApplet *displayA=[[MAK4TaskApplet alloc] initWithAssets:directory model:shared],*displayB=[[MAK4TaskApplet alloc] initWithAssets:directory model:shared];
 [displayA start];[displayB start];
 check::that([displayA.items isEqual:@[first]] && [displayB.items isEqual:@[first]],"Both displays receive the initial task snapshot");
 shared.fixture=@[second];
 for(int i=0;i<4;++i)[NSWorkspace.sharedWorkspace.notificationCenter postNotificationName:NSWorkspaceDidLaunchApplicationNotification object:nil];
 pump();check::that([displayA.items isEqual:@[second]] && [displayB.items isEqual:@[second]],"Workspace event bursts publish the changed tasks to both displays");
 [displayA stop];shared.fixture=@[first,second];[NSWorkspace.sharedWorkspace.notificationCenter postNotificationName:NSWorkspaceDidLaunchApplicationNotification object:nil];pump();
 check::that(displayA.items.count==1 && displayB.items.count==2,"Stopping one display preserves collection for another");
 [displayB stop];shared.fixture=@[];[NSWorkspace.sharedWorkspace.notificationCenter postNotificationName:NSWorkspaceDidTerminateApplicationNotification object:nil];pump();
 check::that([displayA.items isEqual:@[second]] && [displayB.items isEqual:@[first,second]],"Stopped displays receive no later task publications");
 [window close];
 mak4_task_art_close(theme);
 return check::finish("Task applet");
}catch(const std::exception &error){fprintf(stderr,"%s\n",error.what());return 1;}}}
