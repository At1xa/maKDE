#import "../src/panel/preview.hpp"
#include <cstdio>
#include <stdexcept>
static unsigned failures;
static void check(bool value,const char *message){printf("%s: %s\n",value?"PASS":"FAIL",message);if(!value)++failures;}
@interface PreviewFixture : MAK4DockItems
@property(nonatomic,copy) NSArray *fixture;
@property(nonatomic) NSUInteger reads;
@end
@implementation PreviewFixture
- (NSArray *)snapshot {++self.reads;return self.fixture;}
@end
static NSDictionary *item(NSString *url){return @{@"id":url,@"url":url,@"role":@"application",@"label":@"Fixture app",@"active":@YES,@"running":@YES};}
static void pump(){[NSRunLoop.mainRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:.05]];}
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
 check(view.contentFits && view.taskApplet.taskButtons.count==1 && !window.visible,"Shared preview adopts a preloaded model without displaying a window");
 NSSize required=view.intrinsicContentSize;
 check(required.width>NSWidth(view.taskApplet.frame) && required.width<800 && required.height==24,"Intrinsic width includes real task/clock metrics and Oxygen insets");
 NSArray *children=view.accessibilityChildren;
 check(children.count==2 && [[children[1] accessibilityRole] isEqual:NSAccessibilityStaticTextRole] && [[children[1] accessibilityValue] length]>0,"Clock text and application group are exposed to accessibility");
 NSRect originalClock=[children[1] accessibilityFrame];NSPoint origin=window.frame.origin;[window setFrameOrigin:NSMakePoint(origin.x+30,origin.y+40)];
 NSRect shifted=[children[1] accessibilityFrame];
 check(NSMinX(shifted)==NSMinX(originalClock)+30 && NSMinY(shifted)==NSMinY(originalClock)+40,"Clock accessibility frame follows window movement without a layout pass");
 NSRect clock=[window convertRectFromScreen:[children[1] accessibilityFrame]];
 check(NSMaxX(view.taskApplet.frame)+4<=NSMinX(clock) && NSMaxX(clock)<=800,"Interactive clock and tasks occupy disjoint allocator slots");
 view.renderingScale=2;[view layoutSubtreeIfNeeded];
 check(view.taskApplet.renderingScale==2,"Forced offscreen resolution reaches both panel and task artwork");
 check([view.taskApplet.taskButtons[0] acceptsFirstMouse:nil],"Nonactivating task buttons accept the first mouse click");
 NSData *pixels=capture(view);check(pixels.length>0 && [pixels isEqual:capture(view)],"Shared view renders stable cached Oxygen pixels");
 [window setContentSize:NSMakeSize(required.width,24)];[view layoutSubtreeIfNeeded];
 check(view.contentFits && view.intrinsicContentSize.width==required.width,"Offscreen export's intrinsic width fits the interactive composition exactly");
 [window setContentSize:NSMakeSize(20,24)];[view layoutSubtreeIfNeeded];
 check(!view.contentFits && view.taskApplet.hidden && view.accessibilityChildren.count==0,"Overflow hides non-fitting controls from drawing and AX without overlap");
 [window setContentSize:NSMakeSize(800,48)];[view layoutSubtreeIfNeeded];
 check(view.contentFits && !view.taskApplet.hidden && NSHeight(view.taskApplet.frame)>24 && capture(view).length>0,"Thick layout restores controls and shared stacked clock rendering");
 [view start];NSUInteger reads=model.reads;[view start];
 check(model.reads==reads,"Repeated preview start keeps one model subscription");
 model.fixture=@[item(@"file:///Applications/OtherFixture.app")];
 [NSWorkspace.sharedWorkspace.notificationCenter postNotificationName:NSWorkspaceDidActivateApplicationNotification object:nil];pump();[view layoutSubtreeIfNeeded];
 check(model.reads==reads+1 && [view.taskApplet.items isEqual:model.fixture],"Running preview follows application snapshots through one subscription");
 [view stop];[view stop];reads=model.reads;
 [NSWorkspace.sharedWorkspace.notificationCenter postNotificationName:NSWorkspaceDidActivateApplicationNotification object:nil];pump();
 check(model.reads==reads,"Preview stop releases model collection and queued event delivery");
 weak=view;window.contentView=nil;view=nil;[window close];
 }
 check(weak==nil,"Stopped preview releases its view and clock observers without retention");
 puts(failures?"Panel preview: FAILED":"Panel preview: passed");return failures?1:0;
}catch(const std::exception &error){fprintf(stderr,"%s\n",error.what());return 1;}}}
