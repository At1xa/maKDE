#import "task-applet.hpp"
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#include <objc/runtime.h>
#include "task-image.hpp"
#include "task-geometry.h"
#include "task-badge.h"
#include "badge-text.h"
#include "presentation-cache.h"
#include "../menubar/popup-anchor.h"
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
// KDE icon themes draw application icons to fill their canvas, while macOS app icons
// keep transparent margins and a soft shadow (Big Sur grid: 824 of 1024). Kirigami's
// painted icon square therefore receives only the artwork: its alpha >= 96 bounds at
// 256 px, squared about its centre and kept inside the image.
static NSRect taskIconContent(NSImage *image){
 if(!image || image.size.width<=0 || image.size.height<=0)return NSZeroRect;
 static const char contentKey=0;
 if(NSValue *cached=objc_getAssociatedObject(image,&contentKey))return cached.rectValue;
 NSRect proposed=NSMakeRect(0,0,256,256);
 CGImageRef bitmap=[image CGImageForProposedRect:&proposed context:nil hints:nil];
 if(!bitmap)return NSZeroRect;
 double pw=CGImageGetWidth(bitmap),ph=CGImageGetHeight(bitmap);
 CGRect b;try{b=imageBounds(bitmap,96);}catch(...){return NSZeroRect;}
 NSRect result=NSZeroRect;
 if(!CGRectIsEmpty(b)){
  double side=std::max(b.size.width,b.size.height),cx=CGRectGetMidX(b),cy=CGRectGetMidY(b);
  side=std::min(side,std::min(pw,ph));
  double x=std::clamp(cx-side/2,0.0,pw-side),top=std::clamp(cy-side/2,0.0,ph-side);
  // Pixel rows run top-down; NSImage coordinates run bottom-up in points.
  double sx=image.size.width/pw,sy=image.size.height/ph;
  result=NSMakeRect(x*sx,(ph-top-side)*sy,side*sx,side*sy);
 }
 objc_setAssociatedObject(image,&contentKey,[NSValue valueWithRect:result],OBJC_ASSOCIATION_RETAIN_NONATOMIC);
 return result;
}
static NSImage *sharedFileIcon(NSString *urlString){
 static NSMutableDictionary<NSString *,NSImage *> *cache;
 if(!cache)cache=[NSMutableDictionary new];
 NSString *key=urlString ?: @"";
 if(NSImage *cached=cache[key])return cached;
 NSURL *url=[NSURL URLWithString:key];
 NSImage *icon=url.isFileURL?[NSWorkspace.sharedWorkspace iconForFile:url.path]:[NSWorkspace.sharedWorkspace iconForContentType:[UTType typeWithFilenameExtension:@"webloc"]];
 if(icon){
  if(cache.count>=256)[cache removeAllObjects];
  cache[key]=icon;
 }
 return icon;
}
@interface MAK4TaskButton : NSButton {
@public struct mak4_task_frames frames;
}
@property(nonatomic,copy) NSString *identity;
@property(nonatomic,readonly,strong) NSImage *frameImage;
@property(nonatomic,readonly,strong) NSImage *hoverImage;
@property(nonatomic,strong) NSImage *iconImage;
@property(nonatomic) NSRect iconRect;
@property(nonatomic) NSRect iconBox;
@property(nonatomic,copy) NSString *badgeText;
@property(nonatomic) struct mak4_badge_colors badgeColors;
@property(nonatomic) CGFloat scale;
@property(nonatomic) BOOL active;
@property(nonatomic,copy) NSMenu *(^contextMenu)(void);
@property(nonatomic,copy) CGFloat (^popupEdge)(void);
@property(nonatomic,copy) BOOL (^topEdge)(void);
@property(nonatomic,readonly) MAK4DockAction dockAction;
@end
@implementation MAK4TaskButton {
 NSTrackingArea *_tracking;
 BOOL _hover;
 NSEventModifierFlags _pressModifiers;
 NSImage *_highlighted;
 struct mak4_badge_layout _badge;
 struct mak4_badge_text _badgeTextCache;
 NSString *_badgeString;
 NSRect _iconContent; // the artwork's square in image coordinates (NSZeroRect: whole image)
}
- (NSImage *)frameImage{return mak4_task_frames_image(&frames,0);}
- (NSImage *)hoverImage{return mak4_task_frames_image(&frames,1);}
- (void)dealloc{mak4_task_frames_clear(&frames);mak4_badge_text_clear(&_badgeTextCache);mak4_badge_clear(&_badge);}
- (void)setIconImage:(NSImage *)image{if(_iconImage==image)return;_iconImage=image;_iconContent=taskIconContent(image);_highlighted=nil;self.needsDisplay=YES;}
- (void)invalidateBadge {mak4_badge_clear(&_badge);_badgeString=nil;}
- (void)setIconRect:(NSRect)rect{if(NSEqualRects(_iconRect,rect))return;_iconRect=rect;_highlighted=nil;[self invalidateBadge];self.needsDisplay=YES;}
- (void)setIconBox:(NSRect)rect{if(NSEqualRects(_iconBox,rect))return;_iconBox=rect;[self invalidateBadge];}
- (void)setBadgeColors:(struct mak4_badge_colors)colors {
 bool same=true;for(int i=0;i<3;++i)same&=_badgeColors.text[i]==colors.text[i] && _badgeColors.background[i]==colors.background[i] && _badgeColors.highlight[i]==colors.highlight[i];
 if(same)return;_badgeColors=colors;[self invalidateBadge];self.needsDisplay=YES;
}
- (void)setBadgeText:(NSString *)text{if(text==_badgeText || [text isEqual:_badgeText])return;_badgeText=[text copy];self.needsDisplay=YES;}
- (void)setScale:(CGFloat)scale{if(_scale==scale)return;_scale=scale;_highlighted=nil;self.needsDisplay=YES;}
// Built on first hover at the painted pixel size and kept until icon/geometry change.
- (NSImage *)highlightedIcon {
 if(_highlighted || !_iconImage)return _highlighted ?: _iconImage;
 CGFloat scale=_scale ?: 2;size_t w=(size_t)std::lround(NSWidth(_iconRect)*scale),h=(size_t)std::lround(NSHeight(_iconRect)*scale);
 if(!w || !h)return _iconImage;
 oxygenPanel::Owned<CGContextRef,CGContextRelease> context(oxygenPanel::context(w,h));
 NSGraphicsContext *graphics=[NSGraphicsContext graphicsContextWithCGContext:context flipped:NO];
 [NSGraphicsContext saveGraphicsState];NSGraphicsContext.currentContext=graphics;
 [_iconImage drawInRect:NSMakeRect(0,0,w,h) fromRect:_iconContent operation:NSCompositingOperationCopy fraction:1];
 [NSGraphicsContext restoreGraphicsState];
 mak4_icon_highlight((uint8_t *)CGBitmapContextGetData(context),w*h,0.7);
 oxygenPanel::Owned<CGImageRef,CGImageRelease> image(CGBitmapContextCreateImage(context));
 _highlighted=[[NSImage alloc] initWithCGImage:image size:_iconRect.size];return _highlighted;
}
- (void)updateTrackingAreas {
 if(!_tracking){
  _tracking=[[NSTrackingArea alloc] initWithRect:NSZeroRect options:NSTrackingMouseEnteredAndExited|NSTrackingActiveAlways|NSTrackingInVisibleRect owner:self userInfo:nil];
  [self addTrackingArea:_tracking];
 }
 [super updateTrackingAreas];
}
- (void)mouseEntered:(NSEvent *)event{(void)event;_hover=YES;self.needsDisplay=YES;}
- (void)mouseExited:(NSEvent *)event{(void)event;_hover=NO;self.needsDisplay=YES;}
- (const struct mak4_badge_layout *)badgeLayout {
 CFStringRef text=mak4_badge_text(&_badgeTextCache,(__bridge CFStringRef)_badgeText,NULL);
 NSString *label=(__bridge NSString *)text;
 if(label!=_badgeString && ![label isEqual:_badgeString]){
  struct mak4_task_rect box{NSMinX(_iconBox),NSMinY(_iconBox),NSWidth(_iconBox),NSHeight(_iconBox)};
  if(mak4_badge_prepare(&_badge,text,box,{NSMinX(_iconRect),NSMinY(_iconRect),NSWidth(_iconRect)},nullptr,&_badgeColors))_badgeString=[label copy];
 }
 return &_badge;
}
- (void)drawRect:(NSRect)dirty {
 (void)dirty;NSImage *frame=_hover?self.hoverImage:self.frameImage;
 // Both images are top-row-first; respecting the flipped context keeps them upright.
 [frame drawInRect:self.bounds fromRect:NSZeroRect operation:NSCompositingOperationSourceOver fraction:1 respectFlipped:YES hints:nil];
 NSImage *icon=_hover?self.highlightedIcon:self.iconImage;
 NSRect content=_hover?NSZeroRect:_iconContent; // the highlighted copy is already fitted
 const struct mak4_badge_layout *badge=[self badgeLayout];
 if(!badge->line){[icon drawInRect:self.iconRect fromRect:content operation:NSCompositingOperationSourceOver fraction:1 respectFlipped:YES hints:nil];return;}
 // TaskBadgeOverlay: the mask is cut out of the icon only, then the badge drawn.
 CGContextRef context=NSGraphicsContext.currentContext.CGContext;
 CGContextBeginTransparencyLayer(context,nullptr);
 [icon drawInRect:self.iconRect fromRect:content operation:NSCompositingOperationSourceOver fraction:1 respectFlipped:YES hints:nil];
 mak4_badge_cut(context,badge);
 CGContextEndTransparencyLayer(context);
 mak4_badge_draw(context,badge,&_badgeColors);
}
// One convention for the button: top-left origin, matching QML/FrameSvg and
// Task geometry grows down from the top. NSButton already flips.
- (BOOL)isFlipped{return YES;}
- (BOOL)acceptsFirstMouse:(NSEvent *)event{(void)event;return YES;}
- (BOOL)isAccessibilitySelected{return self.active;}
// Modifier state belongs to the mouse-tracking scope, never a stale app event.
- (void)mouseDown:(NSEvent *)event {
 if(event.modifierFlags & NSEventModifierFlagControl){[self rightMouseDown:event];return;}
 _pressModifiers=event.modifierFlags;
 @try {[super mouseDown:event];} @finally {_pressModifiers=0;}
}
- (void)rightMouseDown:(NSEvent *)event {
 NSMenu *menu=self.contextMenu?self.contextMenu():nil;
 if(!menu)return;
 CGFloat edge=self.popupEdge?self.popupEdge():NAN;
 if(std::isnan(edge) || !self.window){[NSMenu popUpContextMenu:menu withEvent:event forView:self];return;}
 NSRect rect=[self.window convertRectToScreen:[self convertRect:self.bounds toView:nil]];
 [menu popUpMenuPositioningItem:nil atLocation:mak4_popup_menu_location(menu,NSMinX(rect),edge,self.topEdge && self.topEdge()) inView:nil];
}
- (BOOL)accessibilityPerformShowMenu {
 NSMenu *menu=self.contextMenu?self.contextMenu():nil;if(!self.enabled || !menu)return NO;
 [menu popUpMenuPositioningItem:nil atLocation:NSMakePoint(0,NSHeight(self.bounds)) inView:self];return YES;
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
 struct mak4_badge_colors _badgeColors;
 MAK4DockItems *_model;
 std::shared_ptr<oxygenTask::Theme> _theme;
 NSMutableDictionary<NSString *,MAK4TaskButton *> *_buttons;
 NSMutableDictionary<NSString *,NSImage *> *_icons;
 id _subscription;
 NSArray<NSButton *> *_taskButtons;
 uint64_t _themeRevision;
 mak4_task_counts _counts;
}
- (instancetype)initWithAssets:(NSString *)directory model:(MAK4DockItems *)model {
 if((self=[super initWithFrame:NSMakeRect(0,0,0,24)])){
  _badgeColors=mak4_badge_colors(nullptr);
  _theme=taskTheme(directory.fileSystemRepresentation);
  _assetsDirectory=[directory copy];
  _model=model;_buttons=[NSMutableDictionary new];_icons=[NSMutableDictionary new];_items=@[];_topEdge=YES;_popupEdge=NAN;
  self.accessibilityRole=NSAccessibilityGroupRole;self.accessibilityLabel=@"Applications";
 }
 return self;
}
- (NSArray *)accessibilityChildren{return self.taskButtons;}
- (void)setAssetsDirectory:(NSString *)directory {
 if([_assetsDirectory isEqual:directory])return;
 auto theme=taskTheme(directory.fileSystemRepresentation);
 _assetsDirectory=[directory copy];_theme=std::move(theme);
 ++_themeRevision;
 [self invalidateIntrinsicContentSize];self.needsLayout=YES;self.needsDisplay=YES;
}
- (NSArray<NSButton *> *)taskButtons {
 return _taskButtons ?: @[];
}
- (BOOL)activeItem:(NSDictionary *)item {
 return _activePID?(_activePID.intValue>0 && [item[@"pids"] containsObject:_activePID]):[item[@"active"] boolValue];
}
- (void)setActivePID:(NSNumber *)pid {
 if(_activePID==pid || [_activePID isEqual:pid])return;
 _activePID=[pid copy];
 for(NSDictionary *item in _items)_buttons[item[@"id"]].active=[self activeItem:item];
 self.needsLayout=YES;
}
- (void)setItems:(NSArray<NSDictionary *> *)items {
 if([_items isEqual:items])return;_items=[items copy];_counts=mak4_task_count_items(_items);
 NSMutableSet *keep=[NSMutableSet new];
 for(NSDictionary *item in _items){
  if([item[@"role"] isEqual:@"spacer"])continue;
  NSString *identity=item[@"id"];[keep addObject:identity];MAK4TaskButton *button=_buttons[identity];
  if(!button){
   button=[[MAK4TaskButton alloc] initWithFrame:NSZeroRect];button.identity=identity;
   button.bordered=NO;button.focusRingType=NSFocusRingTypeNone;button.target=self;button.action=@selector(openTask:);
   __weak MAK4TaskApplet *weak=self;
   button.contextMenu=^NSMenu *{MAK4TaskApplet *owner=weak;return owner?[owner->_model contextMenuForItem:identity]:nil;};
   button.popupEdge=^CGFloat{MAK4TaskApplet *owner=weak;return owner?owner.popupEdge:NAN;};
   button.topEdge=^BOOL{return weak.topEdge;};
   _buttons[identity]=button;[self addSubview:button];
  }
  button.badgeText=item[@"badge"];button.badgeColors=_badgeColors;
  button.active=[self activeItem:item];button.toolTip=item[@"label"];button.accessibilityLabel=item[@"label"];
  NSImage *icon=[item[@"bundleIdentifier"] isEqual:@"com.apple.finder"]?self.finderIcon:nil;
  if(!icon)icon=_icons[identity];
  if(!icon){
   icon=sharedFileIcon(item[@"url"]);
   if(icon)_icons[identity]=icon;
  }
  button.iconImage=icon;
 }
 for(NSString *identity in [_buttons.allKeys copy])if(![keep containsObject:identity]){MAK4TaskButton *removed=_buttons[identity];removed.enabled=NO;removed.target=nil;removed.action=nullptr;[removed removeFromSuperview];[_buttons removeObjectForKey:identity];[_icons removeObjectForKey:identity];}
 _taskButtons=mak4_task_button_array(_items,_buttons);
 [self invalidateIntrinsicContentSize];self.needsLayout=YES;
}
- (void)setFinderIcon:(NSImage *)icon{_finderIcon=icon;for(NSDictionary *item in _items)if([item[@"bundleIdentifier"] isEqual:@"com.apple.finder"])_buttons[item[@"id"]].iconImage=icon ?: _icons[item[@"id"]];self.needsDisplay=YES;}
- (void)setColorsFile:(NSString *)path {
 _colorsFile=[path copy];_badgeColors=mak4_badge_colors(path.fileSystemRepresentation);
 for(MAK4TaskButton *button in _buttons.allValues){button.badgeColors=_badgeColors;button.needsDisplay=YES;}
}
- (void)setRenderingScale:(CGFloat)scale{NSParameterAssert(scale==0 || scale==1 || scale==2);if(_renderingScale==scale)return;_renderingScale=scale;self.needsLayout=YES;}
- (void)setTopEdge:(BOOL)top{if(_topEdge==top)return;_topEdge=top;[self invalidateIntrinsicContentSize];self.needsLayout=YES;}
static bool isLauncher(NSDictionary *item){return [item[@"bundleIdentifier"] isEqual:@"com.apple.finder"];}
// The launcher applet's width plus the containment spacing after it (0 without one).
- (double)launcherSpace {
 if(!_counts.launcher)return 0;
 double height=NSHeight(self.bounds),slot=mak4_task_launcher_width(height,self.launcherInset);
 // Finder shares the task icon box, so a deep containment inset cannot clip it.
 if(_theme){
  auto m=_theme->margins(_topEdge);mak4_task_insets insets{m.left,m.top,m.right,m.bottom};
  slot=std::max(slot,mak4_task_icon_box(mak4_task_maximum_width(height,insets),height,mak4_task_maximum_width(height,insets),insets).width);
 }
 return slot+MAK4_TASK_APPLET_SPACING;
}
- (NSUInteger)taskCount{return _counts.tasks;}
- (void)setLauncherInset:(CGFloat)inset{if(_launcherInset==inset)return;_launcherInset=inset;[self invalidateIntrinsicContentSize];self.needsLayout=YES;}
- (NSSize)intrinsicContentSize {
 if(!_theme)return NSMakeSize(0,NSHeight(self.bounds));
 auto m=_theme->margins(_topEdge);double height=NSHeight(self.bounds);
 return NSMakeSize(self.launcherSpace+mak4_task_maximum_width(height,{m.left,m.top,m.right,m.bottom})*self.taskCount,height);
}
- (CGFloat)minimumContentWidth {
 if(!_theme || NSHeight(self.bounds)<=0)return 0;
 auto m=_theme->margins(_topEdge);
 return self.launcherSpace+mak4_task_minimum_width(NSHeight(self.bounds),{m.left,m.top,m.right,m.bottom})*self.taskCount;
}
- (void)setFrameSize:(NSSize)size{[super setFrameSize:size];[self invalidateIntrinsicContentSize];self.needsLayout=YES;}
- (void)viewDidChangeBackingProperties{[super viewDidChangeBackingProperties];self.needsLayout=YES;}
- (void)layout {
 [super layout];if(!_theme)return;
 auto m=_theme->margins(_topEdge);double height=NSHeight(self.bounds);if(height<=0)return;
 double width=mak4_task_maximum_width(height,{m.left,m.top,m.right,m.bottom}),x=0,launcherSpace=self.launcherSpace;
 if(self.taskCount)width=std::min(width,std::max(0.0,NSWidth(self.bounds)-launcherSpace)/self.taskCount);
 double scale=self.renderingScale ?: self.window.backingScaleFactor ?: NSScreen.mainScreen.backingScaleFactor;if(scale!=1 && scale!=2)scale=2;
 auto icon=mak4_task_icon(width,height,width,{m.left,m.top,m.right,m.bottom},scale);
 auto box=mak4_task_icon_box(width,height,width,{m.left,m.top,m.right,m.bottom});
 for(NSDictionary *item in _items){
  MAK4TaskButton *button=_buttons[item[@"id"]];
  if(isLauncher(item)){
   double slot=launcherSpace-MAK4_TASK_APPLET_SPACING;
   double offset=(slot-width)/2;
   if(button){
    button.frame=NSMakeRect(x,0,slot,height);
    mak4_task_frame_key key{_themeRevision,UINT_MAX,_topEdge,slot,height,scale};
    if(!mak4_task_frames_match(&button->frames,&key)){mak4_task_frames_set(&button->frames,&key,nullptr,nullptr);button.needsDisplay=YES;}
    button.iconBox=NSMakeRect(box.x+offset,box.y,box.width,box.height);
    button.scale=scale;button.iconRect=NSMakeRect(icon.x+offset,icon.y,icon.size,icon.size);
   }
   x+=launcherSpace;continue;
  }
  if(button){
   button.frame=NSMakeRect(x,0,width,height);
   auto state=button.active?oxygenTask::State::Focus:[item[@"running"] boolValue]?oxygenTask::State::Normal:oxygenTask::State::Launcher;
   mak4_task_frame_key key{_themeRevision,unsigned(state),_topEdge,width,height,scale};
   if(!mak4_task_frames_match(&button->frames,&key)){
    oxygenPanel::Owned<CGImageRef,CGImageRelease> normal(_theme->image(_topEdge,state,false,width,height,scale));
    oxygenPanel::Owned<CGImageRef,CGImageRelease> hover(_theme->image(_topEdge,state,true,width,height,scale));
    mak4_task_frames_set(&button->frames,&key,normal,hover);
    button.needsDisplay=YES;
   }
   button.iconBox=NSMakeRect(box.x,box.y,box.width,box.height);
   button.scale=scale;button.iconRect=NSMakeRect(icon.x,icon.y,icon.size,icon.size);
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
