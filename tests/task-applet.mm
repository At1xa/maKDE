#import "../src/panel/task-applet.hpp"
#include "../src/panel/task-image.hpp"
#include "../src/panel/task-geometry.hpp"
#include <cstdio>
static unsigned failures;
static void check(bool pass,const char *message){printf("%s: %s\n",pass?"PASS":"FAIL",message);if(!pass)++failures;}
static NSDictionary *item(NSString *identity,bool running,bool active){return @{@"id":identity,@"url":identity,@"label":identity,@"role":@"application",@"running":@(running),@"active":@(active)};}
static NSData *capture(NSView *view){
 NSBitmapImageRep *rep=[view bitmapImageRepForCachingDisplayInRect:view.bounds];
 [view cacheDisplayInRect:view.bounds toBitmapImageRep:rep];
 return [rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}];
}
@interface AppletFixtureModel : MAK4DockItems
@property(nonatomic,copy) NSArray *fixture;
@property(nonatomic) NSUInteger reads;
@property(nonatomic) MAK4DockAction lastAction;
@property(nonatomic,copy) NSString *lastTarget;
@end
@implementation AppletFixtureModel
- (NSArray *)snapshot {++self.reads;return self.fixture;}
- (void)performAction:(MAK4DockAction)action item:(NSString *)identity completion:(void (^)(NSError *))completion {self.lastAction=action;self.lastTarget=identity;completion(nil);}
@end
static void mouseClick(NSButton *button,NSEventModifierFlags flags){
 NSPoint point=[button convertPoint:NSMakePoint(NSMidX(button.bounds),NSMidY(button.bounds)) toView:nil];
 NSEvent *down=[NSEvent mouseEventWithType:NSEventTypeLeftMouseDown location:point modifierFlags:flags timestamp:NSProcessInfo.processInfo.systemUptime windowNumber:button.window.windowNumber context:nil eventNumber:1 clickCount:1 pressure:1];
 NSEvent *up=[NSEvent mouseEventWithType:NSEventTypeLeftMouseUp location:point modifierFlags:flags timestamp:down.timestamp+0.01 windowNumber:button.window.windowNumber context:nil eventNumber:2 clickCount:1 pressure:0];
 [NSApp postEvent:up atStart:YES];[button mouseDown:down];
}
static void pump(){[NSRunLoop.mainRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];}
int main(int argc,char **argv){@autoreleasepool{try{
 if(argc!=2)return 2;
 [NSApplication sharedApplication];[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
 NSString *directory=[NSString stringWithUTF8String:argv[1]];
 oxygenTask::Theme theme(argv[1]);
 check(theme.prefix(true,oxygenTask::State::Focus,false)=="north-focus" && theme.prefix(false,oxygenTask::State::Focus,false)=="focus","Directional task frames use KDE's fallback order");
 check(theme.prefix(true,oxygenTask::State::Focus,true)=="north-hover" && theme.prefix(true,oxygenTask::State::Launcher,true).empty(),"Hover prefixes fall back to Oxygen's supplied artwork");
 check(theme.image(true,oxygenTask::State::Launcher,false,28,24,2)==nullptr,"Idle launcher has no invented frame");
 bool geometry=true,visible=true;
 for(bool top:{false,true})for(auto state:{oxygenTask::State::Normal,oxygenTask::State::Focus,oxygenTask::State::Minimized,oxygenTask::State::Attention})for(double height:{24.,48.})for(double scale:{1.,2.}){
  oxygenPanel::Owned<CGImageRef,CGImageRelease> image(theme.image(top,state,false,height+4,height,scale));
  geometry&=CGImageGetWidth(image)==size_t((height+4)*scale) && CGImageGetHeight(image)==size_t(height*scale);
  auto pixels=imagePixels(image);bool alpha=false;for(size_t i=3;i<pixels.size();i+=4)alpha|=pixels[i]!=0;visible&=alpha;
 }
 check(geometry && visible,"All Oxygen task states render at 24/48 points and 1x/2x");
 auto a=theme.image(true,oxygenTask::State::Focus,false,28,24,2),b=theme.image(true,oxygenTask::State::Focus,false,28,24,2);
 check(a==b && theme.cached()<=32,"Repeated frame requests reuse a bounded immutable cache");CGImageRelease(a);CGImageRelease(b);
 auto margins=theme.margins(true);auto icon=kdeTask::icon(28,24,28,{margins.left,margins.top,margins.right,margins.bottom});
 check(fabs((icon.x+icon.size/2)-14)<1e-9 && icon.size>0 && icon.y>=0 && icon.y+icon.size<=24,"KDE task margins keep icons centered inside the applet");
 AppletFixtureModel *actions=[AppletFixtureModel new];
 MAK4TaskApplet *view=[[MAK4TaskApplet alloc] initWithAssets:directory model:actions];
 NSDictionary *first=item(@"file:///Applications/First.app",true,true),*second=item(@"file:///Applications/Second.app",false,false);
 view.items=@[first,second];view.frame=NSMakeRect(0,0,56,24);
 NSWindow *window=[[NSWindow alloc] initWithContentRect:view.frame styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:YES];window.releasedWhenClosed=NO;window.contentView=view;
 [view layoutSubtreeIfNeeded];
 check(view.taskButtons.count==2 && !window.visible && !window.keyWindow,"Applet builds offscreen without taking focus");
 NSButton *firstButton=view.taskButtons[0],*secondButton=view.taskButtons[1];
 check([firstButton.accessibilityLabel isEqual:first[@"label"]] && firstButton.isAccessibilitySelected,"Task buttons expose native accessibility labels and selection");
 __block NSString *opened=nil;view.activateItem=^(NSString *identity){opened=identity;};
 [secondButton performClick:nil];check([opened isEqual:second[@"id"]],"Control activation routes the item's stable identity");
 opened=nil;BOOL pressed=[firstButton accessibilityPerformPress];
 check(pressed && [opened isEqual:first[@"id"]],"Accessibility press reaches the same native activation path");
 mouseClick(secondButton,NSEventModifierFlagCommand);
 check(actions.lastAction==MAK4DockActionReveal && [actions.lastTarget isEqual:second[@"id"]],"Command-click reveals the exact task through the model");
 actions.lastTarget=nil;opened=nil;[secondButton accessibilityPerformPress];
 check(!actions.lastTarget && [opened isEqual:second[@"id"]],"AX press after Command-click performs ordinary activation");
 actions.lastTarget=nil;opened=nil;[secondButton performClick:nil];
 check(!actions.lastTarget && [opened isEqual:second[@"id"]],"Programmatic click cannot reuse mouse modifiers");
 actions.lastTarget=nil;opened=nil;mouseClick(secondButton,0);
 check(!actions.lastTarget && [opened isEqual:second[@"id"]],"Unmodified mouse click keeps the primary activation path");
 NSData *normal=capture(firstButton);
 NSEvent *enter=[NSEvent enterExitEventWithType:NSEventTypeMouseEntered location:NSZeroPoint modifierFlags:0 timestamp:0 windowNumber:0 context:nil eventNumber:0 trackingNumber:0 userData:nullptr];
 [firstButton mouseEntered:enter];NSData *hover=capture(firstButton);
 check(normal.length && hover.length && ![normal isEqual:hover],"Hover changes the rendered Oxygen task frame");
 NSEvent *exit=[NSEvent enterExitEventWithType:NSEventTypeMouseExited location:NSZeroPoint modifierFlags:0 timestamp:0 windowNumber:0 context:nil eventNumber:0 trackingNumber:0 userData:nullptr];
 [firstButton mouseExited:exit];check([capture(firstButton) isEqual:normal],"Leaving the task restores its exact cached appearance");
 view.items=@[second,first];[view layoutSubtreeIfNeeded];
 check(view.taskButtons[0]==secondButton && view.taskButtons[1]==firstButton && [view.accessibilityChildren isEqual:view.taskButtons],"Reordering preserves button and AX identity while updating traversal order");
 check(NSMinX(firstButton.frame)>NSMinX(secondButton.frame),"Reordered task geometry matches the model");
 opened=nil;[firstButton performClick:nil];check([opened isEqual:first[@"id"]],"Reordering cannot redirect an existing button to another app");
 view.items=@[second];[view layoutSubtreeIfNeeded];check(view.taskButtons.count==1 && firstButton.superview==nil,"Terminated/removed tasks release their view and icon slot");
 opened=nil;check(![firstButton accessibilityPerformPress] && !opened,"Retained removed AX buttons cannot activate a stale target");
 view.frame=NSMakeRect(0,0,52,48);[view layoutSubtreeIfNeeded];
 check(view.intrinsicContentSize.width==52 && NSHeight(secondButton.frame)==48,"Thick panels resolve task geometry from their actual height");
 view.topEdge=NO;[view layoutSubtreeIfNeeded];check(capture(view).length>0,"Bottom-edge task artwork also renders");
 AppletFixtureModel *shared=[AppletFixtureModel new];shared.fixture=@[first];
 MAK4TaskApplet *displayA=[[MAK4TaskApplet alloc] initWithAssets:directory model:shared],*displayB=[[MAK4TaskApplet alloc] initWithAssets:directory model:shared];
 [displayA start];[displayB start];
 check(shared.reads==1 && [displayA.items isEqual:displayB.items],"Two displays share one initial model read");
 shared.fixture=@[second];
 for(int i=0;i<4;++i)[NSWorkspace.sharedWorkspace.notificationCenter postNotificationName:NSWorkspaceDidActivateApplicationNotification object:nil];
 pump();check(shared.reads==2 && [displayA.items isEqual:shared.fixture] && displayA.items==displayB.items,"Shared event bursts update both applets with one snapshot");
 [displayA stop];shared.fixture=@[first,second];[NSWorkspace.sharedWorkspace.notificationCenter postNotificationName:NSWorkspaceDidLaunchApplicationNotification object:nil];pump();
 check(displayA.items.count==1 && displayB.items.count==2,"Stopping one display preserves collection for another");
 [displayB stop];NSUInteger reads=shared.reads;[NSWorkspace.sharedWorkspace.notificationCenter postNotificationName:NSWorkspaceDidTerminateApplicationNotification object:nil];pump();
 check(shared.reads==reads,"Last subscription releases the Workspace observers");
 [window close];
 puts(failures?"Task applet: FAILED":"Task applet: passed");return failures?1:0;
}catch(const std::exception &error){fprintf(stderr,"%s\n",error.what());return 1;}}}
