// Task Manager applet (src/panel/task-applet.mm): Oxygen task frames and KDE task/badge
// geometry as arithmetic, then buttons, actions, accessibility and the shared model on an
// unshown window with a fixture model.
#import "../src/panel/task-applet.hpp"
#include "../src/panel/task-image.hpp"
#include "../src/panel/task-geometry.hpp"
#include "../src/panel/task-badge.hpp"
#include "check.hpp"
@interface NSButton (BadgeLayoutTest)
- (const taskBadge::Layout &)badgeLayout;
- (void)setBadgeColors:(taskBadge::Colors)colors;
@end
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
 check::that(theme.prefix(true,oxygenTask::State::Focus,false)=="north-focus" && theme.prefix(false,oxygenTask::State::Focus,false)=="focus","Directional task frames use KDE's fallback order");
 check::that(theme.prefix(true,oxygenTask::State::Focus,true)=="north-hover" && theme.prefix(true,oxygenTask::State::Launcher,true).empty(),"Hover prefixes fall back to Oxygen's supplied artwork");
 check::that(theme.image(true,oxygenTask::State::Launcher,false,28,24,2)==nullptr,"Idle launcher has no invented frame");
 bool geometry=true,visible=true;
 for(bool top:{false,true})for(auto state:{oxygenTask::State::Normal,oxygenTask::State::Focus,oxygenTask::State::Minimized,oxygenTask::State::Attention})for(double height:{24.,48.})for(double scale:{1.,2.}){
  oxygenPanel::Owned<CGImageRef,CGImageRelease> image(theme.image(top,state,false,height+4,height,scale));
  geometry&=CGImageGetWidth(image)==size_t((height+4)*scale) && CGImageGetHeight(image)==size_t(height*scale);
  auto pixels=imagePixels(image);bool alpha=false;for(size_t i=3;i<pixels.size();i+=4)alpha|=pixels[i]!=0;visible&=alpha;
 }
 check::that(geometry && visible,"All Oxygen task states render at 24/48 points and 1x/2x");
 auto a=theme.image(true,oxygenTask::State::Focus,false,28,24,2),b=theme.image(true,oxygenTask::State::Focus,false,28,24,2);
 check::that(a==b && theme.cached()<=32,"Repeated frame requests reuse a bounded immutable cache");CGImageRelease(a);CGImageRelease(b);
 theme.clear();
 auto cold=theme.image(true,oxygenTask::State::Focus,false,28,24,2);
 auto hot=theme.image(true,oxygenTask::State::Focus,false,29,24,2);
 bool retained=true;
 for(int width=30;width<62;++width){
  auto frame=theme.image(true,oxygenTask::State::Focus,false,width,24,2);CGImageRelease(frame);
  frame=theme.image(true,oxygenTask::State::Focus,false,29,24,2);
  retained&=frame==hot;CGImageRelease(frame);
 }
 check::that(retained,"Frequently used task frame survives cache pressure");
 auto replaced=theme.image(true,oxygenTask::State::Focus,false,28,24,2);
 check::that(replaced!=cold && theme.cached()==32,"Cache evicts an unused frame while retaining its 32-frame bound");
 CGImageRelease(replaced);CGImageRelease(cold);CGImageRelease(hot);
 auto margins=theme.margins(true);auto icon=kdeTask::icon(28,24,28,{margins.left,margins.top,margins.right,margins.bottom});
 check::that(fabs((icon.x+icon.size/2)-14)<1e-9 && icon.size>0 && icon.y>=0 && icon.y+icon.size<=24,"KDE task margins keep icons centered inside the applet");
 check::that(kdeTask::roundedIconSize(15)==15 && kdeTask::roundedIconSize(18)==16 && kdeTask::roundedIconSize(31)==22 && kdeTask::roundedIconSize(47)==32 && kdeTask::roundedIconSize(63)==48 && kdeTask::roundedIconSize(70)==70,"Painted icon sizes follow Kirigami roundedIconSize");
 auto thin=kdeTask::icon(24,22,24,{2,3.01361,2,1},2);
 check::that(thin.size==16 && thin.x==4 && fabs(thin.y-(3.01361+(22-3.01361-1-16)/2))<1e-9,"Kirigami centres the rounded icon inside Task.qml's icon box");
 auto wide=kdeTask::icon(28,24,24,{4,0,4,0},2);
 check::that(wide.size==16,"Task.qml standalone state subtracts horizontal frame margins before rounding");
 auto badgeBox=kdeTask::iconBox(48,48,48,{4,4,4,4});auto badgeIcon=kdeTask::icon(48,48,48,{4,4,4,4});
 auto placed=kdeTask::badge(badgeBox,kdeTask::badgeHeight(badgeIcon),kdeTask::badgeWidth(kdeTask::badgeHeight(badgeIcon),5));
 check::that(badgeIcon.size==32 && kdeTask::badgeHeight(badgeIcon)==14 && placed.badge.x+placed.badge.width==badgeBox.x+badgeBox.width && placed.badge.y==badgeBox.y+2
  && placed.mask.x==placed.badge.x-2 && placed.mask.y==badgeBox.y && placed.mask.width==placed.badge.width+4 && placed.mask.height==18,"Badge geometry follows TaskBadgeOverlay.qml (right edge, offset, grown mask)");
 check::that(kdeTask::badgeWidth(14,5)==14 && kdeTask::badgeWidth(14,30)==34 && !kdeTask::badgeVisible({0,0,20,15}),"Badge width follows Badge.qml implicitWidth; tiny icon boxes show no badge");
 auto badgeText=[](NSString *label){CFStringRef text=taskBadge::text((__bridge CFStringRef)label);NSString *result=text?[(__bridge NSString *)text copy]:nil;if(text)CFRelease(text);return result;};
 check::that([badgeText(@"7") isEqual:@"7"] && [badgeText(@"10000") isEqual:@"9,999+"] && [badgeText(@"-2") isEqual:@"—"] && [badgeText(@"•") isEqual:@"•"] && !badgeText(@"") && !badgeText(nil),"Badge text uses Badge.qml number rules and keeps macOS text labels");
 taskBadge::NumberFormatter numberFormatter;bool localized=true;
 for(long long number:{0,7,999,1000,9999}){
  CFLocaleRef locale=CFLocaleCopyCurrent();
  CFNumberFormatterRef fresh=CFNumberFormatterCreate(nullptr,locale,kCFNumberFormatterDecimalStyle);
  CFNumberRef value=CFNumberCreate(nullptr,kCFNumberLongLongType,&number);
  CFStringRef expected=CFNumberFormatterCreateStringWithNumber(nullptr,fresh,value),actual=numberFormatter.format(number,locale);
  localized&=CFEqual(expected,actual);
  CFRelease(actual);CFRelease(expected);CFRelease(value);CFRelease(fresh);CFRelease(locale);
 }
 check::that(localized,"Reused badge formatting matches fresh locale-aware number formatting");
 auto reusedFormatter=numberFormatter.formatter;CFStringRef formatted=numberFormatter.format(42,numberFormatter.locale);CFRelease(formatted);
 check::that(numberFormatter.formatter==reusedFormatter,"Numeric badge repaints reuse their formatter while the locale is unchanged");
 bool localeChanges=true;
 for(CFStringRef identifier:{CFSTR("de_DE"),CFSTR("en_US"),CFSTR("ar_EG")}){
  CFLocaleRef locale=CFLocaleCreate(nullptr,identifier);
  CFNumberFormatterRef fresh=CFNumberFormatterCreate(nullptr,locale,kCFNumberFormatterDecimalStyle);
  long long number=1234;CFStringRef expected=CFNumberFormatterCreateStringWithValue(nullptr,fresh,kCFNumberLongLongType,&number),actual=numberFormatter.format(number,locale);
  localeChanges&=CFEqual(expected,actual);
  CFRelease(actual);CFRelease(expected);CFRelease(fresh);CFRelease(locale);
 }
 check::that(localeChanges,"Changed locales rebuild numeric badge formatting with the correct grouping and digits");
 auto colors=taskBadge::colors([directory.stringByDeletingLastPathComponent stringByAppendingPathComponent:@"oxygen-tray/colors"].fileSystemRepresentation);
 check::that(colors.background[0]==0 && fabs(colors.highlight[2]-233/255.)<1e-9 && fabs(colors.text[0]-230/255.)<1e-9,"Badge colours come from the Oxygen Plasma theme");
 uint8_t px[8]={128,128,128,255, 64,0,0,128};uint8_t same[8];memcpy(same,px,8);
 oxygenTask::highlight(same,2,0);check::that(!memcmp(same,px,8),"Zero highlight amount is the shader identity");
 oxygenTask::highlight(px,2);
 check::that(px[0]==(uint8_t)lround(pow(128/255.,1/1.9)*255) && px[3]==255 && px[7]==128 && px[4]==(uint8_t)lround(pow(64/255.,1/(2*std::max(.25,.7*128/255.)+.5))*255),"Hover highlight matches Kirigami icon.frag per-pixel gamma");
 AppletFixtureModel *actions=[AppletFixtureModel new];
 MAK4TaskApplet *view=[[MAK4TaskApplet alloc] initWithAssets:directory model:actions];
 NSDictionary *first=item(@"file:///Applications/First.app",true,true),*second=item(@"file:///Applications/Second.app",false,false);
 view.items=@[first,second];view.frame=NSMakeRect(0,0,56,24);
 NSWindow *window=[[NSWindow alloc] initWithContentRect:view.frame styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:YES];window.releasedWhenClosed=NO;window.contentView=view;
 [view layoutSubtreeIfNeeded];
 check::that(view.taskButtons.count==2 && !window.visible && !window.keyWindow,"Applet builds offscreen without taking focus");
 NSButton *firstButton=view.taskButtons[0],*secondButton=view.taskButtons[1];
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
 [firstButton updateTrackingAreas];NSTrackingArea *tracking=nil;
 for(NSTrackingArea *area in firstButton.trackingAreas)if(area.owner==firstButton)tracking=area;
 [firstButton updateTrackingAreas];
 NSUInteger ownedAreas=0;for(NSTrackingArea *area in firstButton.trackingAreas)if(area.owner==firstButton)++ownedAreas;
 check::that(tracking && ownedAreas==1 && [firstButton.trackingAreas containsObject:tracking] && (tracking.options&NSTrackingInVisibleRect),"Task tracking updates reuse one area that follows the visible bounds");
 NSImage *normalFrame=[firstButton valueForKey:@"frameImage"],*hoverFrame=[firstButton valueForKey:@"hoverImage"];
 NSArray *buttonArray=view.taskButtons;
 view.needsLayout=YES;[view layoutSubtreeIfNeeded];
 check::that(view.taskButtons==buttonArray && view.accessibilityChildren==buttonArray,"Unchanged layouts and accessibility queries reuse the item-revision button array");
 check::that(normalFrame && hoverFrame && [firstButton valueForKey:@"frameImage"]==normalFrame && [firstButton valueForKey:@"hoverImage"]==hoverFrame,"Unchanged layouts reuse normal and hover NSImage wrappers");
 NSMutableDictionary *inactive=[first mutableCopy];inactive[@"active"]=@NO;
 view.items=@[inactive,second];[view layoutSubtreeIfNeeded];
 check::that([firstButton valueForKey:@"frameImage"]!=normalFrame,"Changed task state selects a new frame wrapper");
 view.items=@[first,second];[view layoutSubtreeIfNeeded];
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
 NSData *normal=capture(firstButton);
 NSEvent *enter=[NSEvent enterExitEventWithType:NSEventTypeMouseEntered location:NSZeroPoint modifierFlags:0 timestamp:0 windowNumber:0 context:nil eventNumber:0 trackingNumber:0 userData:nullptr];
 [firstButton mouseEntered:enter];NSData *hover=capture(firstButton);
 check::that(normal.length && hover.length && ![normal isEqual:hover],"Hover changes the rendered Oxygen task frame");
 NSEvent *exit=[NSEvent enterExitEventWithType:NSEventTypeMouseExited location:NSZeroPoint modifierFlags:0 timestamp:0 windowNumber:0 context:nil eventNumber:0 trackingNumber:0 userData:nullptr];
 [firstButton mouseExited:exit];check::that([capture(firstButton) isEqual:normal],"Leaving the task restores its exact cached appearance");
 NSMutableDictionary *badged=[first mutableCopy];badged[@"badge"]=@"3";view.items=@[badged,second];[view layoutSubtreeIfNeeded];
 NSData *withBadge=capture(firstButton);
 check::that(withBadge.length && ![withBadge isEqual:normal],"A task badge changes the rendered task");
 CTLineRef badgeLine=[firstButton badgeLayout].line;CFRetain(badgeLine);
 check::that([capture(firstButton) isEqual:withBadge] && [firstButton badgeLayout].line==badgeLine,"Repeated badge repaints reuse CoreText layout and preserve pixels");
 badged=[badged mutableCopy];badged[@"badge"]=@"4";view.items=@[badged,second];[view layoutSubtreeIfNeeded];
 check::that(![capture(firstButton) isEqual:withBadge] && [firstButton badgeLayout].line!=badgeLine,"Changed badge text replaces the cached layout");
 CFRelease(badgeLine);
 NSValue *iconRect=[firstButton valueForKey:@"iconRect"];
 badgeLine=[firstButton badgeLayout].line;CFRetain(badgeLine);
 NSRect smaller=iconRect.rectValue;smaller.size.width-=2;smaller.size.height-=2;
 [firstButton setValue:[NSValue valueWithRect:smaller] forKey:@"iconRect"];
 check::that([firstButton badgeLayout].line!=badgeLine,"Changed icon geometry rebuilds badge layout");
 CFRelease(badgeLine);[firstButton setValue:iconRect forKey:@"iconRect"];
 badgeLine=[firstButton badgeLayout].line;CFRetain(badgeLine);
 taskBadge::Colors changedColors=colors;changedColors.text[0]=1;
 [firstButton setBadgeColors:changedColors];
 check::that([firstButton badgeLayout].line!=badgeLine,"Changed badge colours replace the cached CoreText line");
 CFRelease(badgeLine);[firstButton setBadgeColors:colors];
 view.items=@[first,second];[view layoutSubtreeIfNeeded];check::that([capture(firstButton) isEqual:normal],"Clearing the badge restores the exact task appearance");
 view.items=@[second,first];[view layoutSubtreeIfNeeded];
 check::that(view.taskButtons[0]==secondButton && view.taskButtons[1]==firstButton && [view.accessibilityChildren isEqual:view.taskButtons],"Reordering preserves button and AX identity while updating traversal order");
 check::that(NSMinX(firstButton.frame)>NSMinX(secondButton.frame),"Reordered task geometry matches the model");
 opened=nil;[firstButton performClick:nil];check::that([opened isEqual:first[@"id"]],"Reordering cannot redirect an existing button to another app");
 view.frame=NSMakeRect(0,0,104,48);[view layoutSubtreeIfNeeded];
 check::that([firstButton valueForKey:@"frameImage"]!=normalFrame && NSEqualSizes([[firstButton valueForKey:@"frameImage"] size],firstButton.bounds.size),"Resizing rebuilds task wrappers at the new point size");
 view.items=@[second];[view layoutSubtreeIfNeeded];check::that(view.taskButtons.count==1 && firstButton.superview==nil,"Terminated/removed tasks release their view and icon slot");
 opened=nil;check::that(![firstButton accessibilityPerformPress] && !opened,"Retained removed AX buttons cannot activate a stale target");
 view.frame=NSMakeRect(0,0,52,48);[view layoutSubtreeIfNeeded];
 check::that(view.intrinsicContentSize.width==52 && NSHeight(secondButton.frame)==48,"Thick panels resolve task geometry from their actual height");
 AppletFixtureModel *shared=[AppletFixtureModel new];shared.fixture=@[first];
 MAK4TaskApplet *displayA=[[MAK4TaskApplet alloc] initWithAssets:directory model:shared],*displayB=[[MAK4TaskApplet alloc] initWithAssets:directory model:shared];
 [displayA start];[displayB start];
 check::that(shared.reads==1 && [displayA.items isEqual:displayB.items],"Two displays share one initial model read");
 shared.fixture=@[second];
 for(int i=0;i<4;++i)[NSWorkspace.sharedWorkspace.notificationCenter postNotificationName:NSWorkspaceDidLaunchApplicationNotification object:nil];
 pump();check::that(shared.reads==2 && [displayA.items isEqual:shared.fixture] && displayA.items==displayB.items,"Shared event bursts update both applets with one snapshot");
 [displayA stop];shared.fixture=@[first,second];[NSWorkspace.sharedWorkspace.notificationCenter postNotificationName:NSWorkspaceDidLaunchApplicationNotification object:nil];pump();
 check::that(displayA.items.count==1 && displayB.items.count==2,"Stopping one display preserves collection for another");
 [displayB stop];NSUInteger reads=shared.reads;[NSWorkspace.sharedWorkspace.notificationCenter postNotificationName:NSWorkspaceDidTerminateApplicationNotification object:nil];pump();
 check::that(shared.reads==reads,"Last subscription releases the Workspace observers");
 [window close];
 return check::finish("Task applet");
}catch(const std::exception &error){fprintf(stderr,"%s\n",error.what());return 1;}}}
