#import "task-applet.hpp"
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#include "task-image.hpp"
#include "task-geometry.hpp"
#include <memory>
namespace {
// Views on different displays reuse decoded pieces and immutable frame images.
std::shared_ptr<oxygenTask::Theme> taskTheme(const std::string &directory){
 static std::map<std::string,std::weak_ptr<oxygenTask::Theme>> themes;
 auto found=themes.find(directory);if(found!=themes.end())if(auto theme=found->second.lock())return theme;
 for(auto entry=themes.begin();entry!=themes.end();)if(entry->second.expired())entry=themes.erase(entry);else ++entry;
 auto theme=std::make_shared<oxygenTask::Theme>(directory);themes[directory]=theme;return theme;
}
}
@interface MAK4TaskButton : NSButton
@property(nonatomic,copy) NSString *identity;
@property(nonatomic,strong) NSImage *frameImage;
@property(nonatomic,strong) NSImage *hoverImage;
@property(nonatomic,strong) NSImage *iconImage;
@property(nonatomic) NSRect iconRect;
@property(nonatomic) BOOL active;
@property(nonatomic,readonly) MAK4DockAction dockAction;
@end
@implementation MAK4TaskButton {
 NSTrackingArea *_tracking;
 BOOL _hover;
 NSEventModifierFlags _pressModifiers;
}
- (void)updateTrackingAreas {
 if(_tracking)[self removeTrackingArea:_tracking];
 _tracking=[[NSTrackingArea alloc] initWithRect:NSZeroRect options:NSTrackingMouseEnteredAndExited|NSTrackingActiveAlways|NSTrackingInVisibleRect owner:self userInfo:nil];
 [self addTrackingArea:_tracking];[super updateTrackingAreas];
}
- (void)mouseEntered:(NSEvent *)event{(void)event;_hover=YES;self.needsDisplay=YES;}
- (void)mouseExited:(NSEvent *)event{(void)event;_hover=NO;self.needsDisplay=YES;}
- (void)drawRect:(NSRect)dirty {
 (void)dirty;NSImage *frame=_hover?self.hoverImage:self.frameImage;
 [frame drawInRect:self.bounds fromRect:NSZeroRect operation:NSCompositingOperationSourceOver fraction:1];
 [self.iconImage drawInRect:self.iconRect fromRect:NSZeroRect operation:NSCompositingOperationSourceOver fraction:1 respectFlipped:NO hints:nil];
}
- (BOOL)acceptsFirstMouse:(NSEvent *)event{(void)event;return YES;}
- (BOOL)isAccessibilitySelected{return self.active;}
// Modifier state belongs to the mouse-tracking scope, never a stale app event.
- (void)mouseDown:(NSEvent *)event {
 _pressModifiers=event.modifierFlags;
 @try {[super mouseDown:event];} @finally {_pressModifiers=0;}
}
- (MAK4DockAction)dockAction {
 // The recovered native worker tests Command/Option only. Shift/Control do not
 // change this mask; Command+Option belongs to a separate, unimplemented action.
 return (_pressModifiers & (NSEventModifierFlagCommand|NSEventModifierFlagOption))==NSEventModifierFlagCommand?MAK4DockActionReveal:MAK4DockActionOpen;
}
- (void)performClick:(id)sender {
 NSEventModifierFlags saved=_pressModifiers;_pressModifiers=0;
 @try {[super performClick:sender];} @finally {_pressModifiers=saved;}
}
- (BOOL)accessibilityPerformPress {
 if(!self.enabled)return NO;
 NSEventModifierFlags saved=_pressModifiers;_pressModifiers=0;
 @try {return [self sendAction:self.action to:self.target];} @finally {_pressModifiers=saved;}
}
@end

@implementation MAK4TaskApplet {
 MAK4DockItems *_model;
 std::shared_ptr<oxygenTask::Theme> _theme;
 NSMutableDictionary<NSString *,MAK4TaskButton *> *_buttons;
 NSMutableDictionary<NSString *,NSImage *> *_icons;
 id _subscription;
}
- (instancetype)initWithAssets:(NSString *)directory model:(MAK4DockItems *)model {
 if((self=[super initWithFrame:NSMakeRect(0,0,0,24)])){
  _theme=taskTheme(directory.fileSystemRepresentation);
  _model=model;_buttons=[NSMutableDictionary new];_icons=[NSMutableDictionary new];_items=@[];_topEdge=YES;
  self.accessibilityRole=NSAccessibilityGroupRole;self.accessibilityLabel=@"Applications";
 }
 return self;
}
- (NSArray *)accessibilityChildren{return self.taskButtons;}
- (NSArray<NSButton *> *)taskButtons {
 NSMutableArray *buttons=[NSMutableArray new];for(NSDictionary *item in _items)if(_buttons[item[@"id"]])[buttons addObject:_buttons[item[@"id"]]];return buttons;
}
- (void)setItems:(NSArray<NSDictionary *> *)items {
 if([_items isEqual:items])return;_items=[items copy];
 NSMutableSet *keep=[NSMutableSet new];
 for(NSDictionary *item in _items){
  if([item[@"role"] isEqual:@"spacer"])continue;
  NSString *identity=item[@"id"];[keep addObject:identity];MAK4TaskButton *button=_buttons[identity];
  if(!button){
   button=[[MAK4TaskButton alloc] initWithFrame:NSZeroRect];button.identity=identity;
   button.bordered=NO;button.focusRingType=NSFocusRingTypeNone;button.target=self;button.action=@selector(openTask:);
   _buttons[identity]=button;[self addSubview:button];
  }
  button.active=[item[@"active"] boolValue];button.toolTip=item[@"label"];button.accessibilityLabel=item[@"label"];
  NSImage *icon=_icons[identity];
  if(!icon){
   NSURL *url=[NSURL URLWithString:item[@"url"] ?: @""];
   icon=url.isFileURL?[NSWorkspace.sharedWorkspace iconForFile:url.path]:[NSWorkspace.sharedWorkspace iconForContentType:[UTType typeWithFilenameExtension:@"webloc"]];
   if(icon)_icons[identity]=icon;
  }
  if([item[@"bundleIdentifier"] isEqual:@"com.apple.finder"] && self.finderIcon)icon=self.finderIcon;
  button.iconImage=icon;
 }
 for(NSString *identity in [_buttons.allKeys copy])if(![keep containsObject:identity]){MAK4TaskButton *removed=_buttons[identity];removed.enabled=NO;removed.target=nil;removed.action=nullptr;[removed removeFromSuperview];[_buttons removeObjectForKey:identity];[_icons removeObjectForKey:identity];}
 [self invalidateIntrinsicContentSize];self.needsLayout=YES;
}
- (void)setFinderIcon:(NSImage *)icon{_finderIcon=icon;for(NSDictionary *item in _items)if([item[@"bundleIdentifier"] isEqual:@"com.apple.finder"])_buttons[item[@"id"]].iconImage=icon ?: _icons[item[@"id"]];self.needsDisplay=YES;}
- (void)setRenderingScale:(CGFloat)scale{NSParameterAssert(scale==0 || scale==1 || scale==2);if(_renderingScale==scale)return;_renderingScale=scale;self.needsLayout=YES;}
- (void)setTopEdge:(BOOL)top{if(_topEdge==top)return;_topEdge=top;[self invalidateIntrinsicContentSize];self.needsLayout=YES;}
- (NSSize)intrinsicContentSize {
 if(!_theme)return NSMakeSize(0,NSHeight(self.bounds));
 auto m=_theme->margins(_topEdge);double height=NSHeight(self.bounds);
 return NSMakeSize(kdeTask::maximumWidth(height,{m.left,m.top,m.right,m.bottom})*_items.count,height);
}
- (void)setFrameSize:(NSSize)size{[super setFrameSize:size];[self invalidateIntrinsicContentSize];self.needsLayout=YES;}
- (void)viewDidChangeBackingProperties{[super viewDidChangeBackingProperties];self.needsLayout=YES;}
- (void)layout {
 [super layout];if(!_theme)return;
 auto m=_theme->margins(_topEdge);double height=NSHeight(self.bounds);if(height<=0)return;
 double width=kdeTask::maximumWidth(height,{m.left,m.top,m.right,m.bottom}),x=0;
 double scale=self.renderingScale ?: self.window.backingScaleFactor ?: NSScreen.mainScreen.backingScaleFactor;if(scale!=1 && scale!=2)scale=2;
 for(NSDictionary *item in _items){
  MAK4TaskButton *button=_buttons[item[@"id"]];
  if(button){
   button.frame=NSMakeRect(x,0,width,height);
   auto state=[item[@"active"] boolValue]?oxygenTask::State::Focus:[item[@"running"] boolValue]?oxygenTask::State::Normal:oxygenTask::State::Launcher;
   auto image=[&](bool hover){
    CGImageRef frame=_theme->image(_topEdge,state,hover,width,height,scale);if(!frame)return (NSImage *)nil;
    NSImage *result=[[NSImage alloc] initWithCGImage:frame size:NSMakeSize(width,height)];CGImageRelease(frame);return result;
   };
   button.frameImage=image(false);button.hoverImage=image(true);
   auto icon=kdeTask::icon(width,height,width,{m.left,m.top,m.right,m.bottom});
   button.iconRect=NSMakeRect(icon.x,height-icon.y-icon.size,icon.size,icon.size);button.needsDisplay=YES;
  }
  x+=width;
 }
}
- (void)openTask:(MAK4TaskButton *)button {
 if(_buttons[button.identity]!=button)return;
 MAK4DockAction action=button.dockAction;
 if(action==MAK4DockActionOpen && self.activateItem){self.activateItem(button.identity);return;}
 __weak MAK4TaskApplet *weak=self;
 [_model performAction:action item:button.identity completion:^(NSError *error){MAK4TaskApplet *owner=weak;if(error && owner.activationFailed)owner.activationFailed(error);}];
}
- (void)start {
 if(_subscription)return;__weak MAK4TaskApplet *weak=self;
 _subscription=[_model subscribe:^(NSArray *items,NSUInteger){weak.items=items;}];
}
- (void)stop {if(_subscription){[_model unsubscribe:_subscription];_subscription=nil;}}
- (void)dealloc {if(_subscription)[_model unsubscribe:_subscription];for(NSButton *button in _buttons.allValues){button.enabled=NO;button.target=nil;button.action=nullptr;}}
@end
