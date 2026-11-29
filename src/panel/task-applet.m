#import "task-applet.h"
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include "../image.h"
#include "icon-highlight.h"
#include <math.h>
#include <limits.h>
#include "task-geometry.h"
#include "task-image.h"
#include "task-badge.h"
#include "badge-text.h"
#include "presentation-cache.h"
#include "../menubar/popup-anchor.h"

static void releaseImage(CGImageRef *image){if(*image)CGImageRelease(*image);}
static void releaseContext(CGContextRef *context){if(*context)CGContextRelease(*context);}
static void ensureTaskMenuImagesVisible(NSMenu *menu){
 if(!menu)return;
 SEL sel=@selector(setPreferredImageVisibility:);
 for(NSMenuItem *item in menu.itemArray){
  if(item.image && [item respondsToSelector:sel])((void (*)(id,SEL,NSInteger))objc_msgSend)(item,sel,1);
  if(item.hasSubmenu)ensureTaskMenuImagesVisible(item.submenu);
 }
}
static NSRect taskIconContent(NSImage *image){
 if(!image || image.size.width<=0 || image.size.height<=0)return NSZeroRect;
 static const char contentKey=0;NSValue *cached=objc_getAssociatedObject(image,&contentKey);
 if(cached)return cached.rectValue;
 NSRect proposed=NSMakeRect(0,0,256,256),result=NSZeroRect;
 CGImageRef bitmap=[image CGImageForProposedRect:&proposed context:nil hints:nil];if(!bitmap)return NSZeroRect;
 double pw=CGImageGetWidth(bitmap),ph=CGImageGetHeight(bitmap);size_t width,height;
 unsigned char *pixels=mak4_image_pixels_limit(bitmap,&width,&height,8192);if(!pixels)return NSZeroRect;
 CGRect b=mak4_image_alpha_bounds(pixels,(int)width,(int)height,96);free(pixels);
 if(!CGRectIsEmpty(b)){
  double side=fmin(fmax(b.size.width,b.size.height),fmin(pw,ph));
  double x=fmin(fmax(CGRectGetMidX(b)-side/2,0.0),pw-side),top=fmin(fmax(CGRectGetMidY(b)-side/2,0.0),ph-side);
  double sx=image.size.width/pw,sy=image.size.height/ph;
  result=NSMakeRect(x*sx,(ph-top-side)*sy,side*sx,side*sy);
 }
 objc_setAssociatedObject(image,&contentKey,[NSValue valueWithRect:result],OBJC_ASSOCIATION_RETAIN_NONATOMIC);
 return result;
}
static NSImage *sharedFileIcon(NSString *urlString){
 static NSMutableDictionary<NSString *,NSImage *> *cache;if(!cache)cache=[NSMutableDictionary new];
 NSString *key=urlString ?: @"";NSImage *icon=cache[key];if(icon)return icon;
 NSURL *url=[NSURL URLWithString:key];
 icon=url.isFileURL?[NSWorkspace.sharedWorkspace iconForFile:url.path]:[NSWorkspace.sharedWorkspace iconForContentType:[UTType typeWithFilenameExtension:@"webloc"]];
 if(icon){if(cache.count>=256)[cache removeAllObjects];cache[key]=icon;}
 return icon;
}
@interface MAK4TaskButton : NSButton { @public struct mak4_task_frames frames; }
@property(nonatomic,copy) NSString *identity;
@property(nonatomic,readonly,strong) NSImage *frameImage,*hoverImage;
@property(nonatomic,strong) NSImage *iconImage;
@property(nonatomic) NSRect iconRect,iconBox;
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
 NSTrackingArea *_tracking;BOOL _hover;NSEventModifierFlags _pressModifiers;NSImage *_highlighted;
 struct mak4_badge_layout _badge;struct mak4_badge_text _badgeTextCache;NSString *_badgeString;NSRect _iconContent;
}
- (NSImage *)frameImage{return mak4_task_frames_image(&frames,0);}
- (NSImage *)hoverImage{return mak4_task_frames_image(&frames,1);}
- (void)dealloc{mak4_task_frames_clear(&frames);mak4_badge_text_clear(&_badgeTextCache);mak4_badge_clear(&_badge);}
- (void)invalidateBadge{mak4_badge_clear(&_badge);_badgeString=nil;}
- (void)setIconImage:(NSImage *)image{if(_iconImage==image)return;_iconImage=image;_iconContent=taskIconContent(image);_highlighted=nil;self.needsDisplay=YES;}
- (void)setIconRect:(NSRect)rect{if(NSEqualRects(_iconRect,rect))return;_iconRect=rect;_highlighted=nil;[self invalidateBadge];self.needsDisplay=YES;}
- (void)setIconBox:(NSRect)rect{if(!NSEqualRects(_iconBox,rect)){_iconBox=rect;[self invalidateBadge];}}
- (void)setBadgeColors:(struct mak4_badge_colors)colors{
 if(!memcmp(&_badgeColors,&colors,sizeof(colors)))return;_badgeColors=colors;[self invalidateBadge];self.needsDisplay=YES;
}
- (void)setBadgeText:(NSString *)text{if(text!=_badgeText && ![text isEqual:_badgeText]){_badgeText=[text copy];self.needsDisplay=YES;}}
- (void)setScale:(CGFloat)scale{if(_scale!=scale){_scale=scale;_highlighted=nil;self.needsDisplay=YES;}}
- (NSImage *)highlightedIcon{
 if(_highlighted || !_iconImage)return _highlighted ?: _iconImage;
 CGFloat scale=_scale > 0 ? _scale : 2;
 if(NSWidth(_iconRect)<=0 || NSHeight(_iconRect)<=0)return _iconImage;
 size_t w=(size_t)lround(NSWidth(_iconRect)*scale),h=(size_t)lround(NSHeight(_iconRect)*scale);if(!w || !h)return _iconImage;
 CGContextRef context __attribute__((cleanup(releaseContext)))=mak4_task_art_context(w,h);
 if(!context)return _iconImage;
 [NSGraphicsContext saveGraphicsState];NSGraphicsContext.currentContext=[NSGraphicsContext graphicsContextWithCGContext:context flipped:NO];
 [_iconImage drawInRect:NSMakeRect(0,0,w,h) fromRect:_iconContent operation:NSCompositingOperationCopy fraction:1];
 [NSGraphicsContext restoreGraphicsState];mak4_icon_highlight((uint8_t *)CGBitmapContextGetData(context),w*h,0.7);
 CGImageRef image __attribute__((cleanup(releaseImage)))=CGBitmapContextCreateImage(context);
 return (_highlighted=[[NSImage alloc] initWithCGImage:image size:_iconRect.size]);
}
- (void)updateTrackingAreas{
 if(!_tracking){_tracking=[[NSTrackingArea alloc] initWithRect:NSZeroRect options:NSTrackingMouseEnteredAndExited|NSTrackingActiveAlways|NSTrackingInVisibleRect owner:self userInfo:nil];[self addTrackingArea:_tracking];}
 [super updateTrackingAreas];
}
- (void)mouseEntered:(NSEvent *)event{(void)event;_hover=YES;self.needsDisplay=YES;}
- (void)mouseExited:(NSEvent *)event{(void)event;_hover=NO;self.needsDisplay=YES;}
- (const struct mak4_badge_layout *)badgeLayout{
 CFStringRef text=mak4_badge_text(&_badgeTextCache,(__bridge CFStringRef)_badgeText,NULL);NSString *label=(__bridge NSString *)text;
 if(label!=_badgeString && ![label isEqual:_badgeString]){
  struct mak4_task_rect box={NSMinX(_iconBox),NSMinY(_iconBox),NSWidth(_iconBox),NSHeight(_iconBox)};
  if(mak4_badge_prepare(&_badge,text,box,(struct mak4_task_icon){NSMinX(_iconRect),NSMinY(_iconRect),NSWidth(_iconRect)},NULL,&_badgeColors))_badgeString=[label copy];
 }
 return &_badge;
}
- (void)drawRect:(NSRect)dirty{
 (void)dirty;[(_hover?self.hoverImage:self.frameImage) drawInRect:self.bounds fromRect:NSZeroRect operation:NSCompositingOperationSourceOver fraction:1 respectFlipped:YES hints:nil];
 NSImage *icon=_hover?self.highlightedIcon:self.iconImage;NSRect content=_hover?NSZeroRect:_iconContent;
 const struct mak4_badge_layout *badge=[self badgeLayout];
 if(!badge->line){[icon drawInRect:self.iconRect fromRect:content operation:NSCompositingOperationSourceOver fraction:1 respectFlipped:YES hints:nil];return;}
 CGContextRef context=NSGraphicsContext.currentContext.CGContext;CGContextBeginTransparencyLayer(context,NULL);
 [icon drawInRect:self.iconRect fromRect:content operation:NSCompositingOperationSourceOver fraction:1 respectFlipped:YES hints:nil];
 mak4_badge_cut(context,badge);CGContextEndTransparencyLayer(context);mak4_badge_draw(context,badge,&_badgeColors);
}
- (BOOL)isFlipped{return YES;}
- (BOOL)acceptsFirstMouse:(NSEvent *)event{(void)event;return YES;}
- (BOOL)isAccessibilitySelected{return self.active;}
- (void)mouseDown:(NSEvent *)event{
 if(event.modifierFlags & NSEventModifierFlagControl){[self rightMouseDown:event];return;}
 _pressModifiers=event.modifierFlags;@try{[super mouseDown:event];}@finally{_pressModifiers=0;}
}
- (void)rightMouseDown:(NSEvent *)event{
 @try{
  NSMenu *menu=self.contextMenu?self.contextMenu():nil;if(!menu)return;
  ensureTaskMenuImagesVisible(menu);
  mak4_popup_menu_prepare(menu);
  CGFloat edge=self.popupEdge?self.popupEdge():NAN;
  if(isnan(edge) || !self.window){[NSMenu popUpContextMenu:menu withEvent:event forView:self];return;}
  NSRect rect=[self.window convertRectToScreen:[self convertRect:self.bounds toView:nil]];
  [menu popUpMenuPositioningItem:nil atLocation:mak4_popup_menu_location(menu,NSMinX(rect),edge,self.topEdge && self.topEdge()) inView:nil];
 }@catch(NSException *error){fprintf(stderr,"Panel exception (task rightMouseDown): %s\n",error.reason.UTF8String?:"unknown");}
}
- (BOOL)accessibilityPerformShowMenu{
 @try{
  NSMenu *menu=self.contextMenu?self.contextMenu():nil;if(!self.enabled || !menu)return NO;
  ensureTaskMenuImagesVisible(menu);
  mak4_popup_menu_prepare(menu);
  [menu popUpMenuPositioningItem:nil atLocation:NSMakePoint(0,NSHeight(self.bounds)) inView:self];return YES;
 }@catch(NSException *error){fprintf(stderr,"Panel exception (task accessibilityPerformShowMenu): %s\n",error.reason.UTF8String?:"unknown");return NO;}
}
- (MAK4DockAction)dockAction{return (_pressModifiers & (NSEventModifierFlagCommand|NSEventModifierFlagOption))==NSEventModifierFlagCommand?MAK4DockActionReveal:MAK4DockActionOpen;}
- (BOOL)withoutPressModifiers:(BOOL (^)(void))fn{NSEventModifierFlags s=_pressModifiers;_pressModifiers=0;@try{return fn();}@finally{_pressModifiers=s;}}
- (void)performClick:(id)sender{[self withoutPressModifiers:^{[super performClick:sender];return YES;}];}
- (BOOL)accessibilityPerformPress{return self.enabled && [self withoutPressModifiers:^{return [self sendAction:self.action to:self.target];}];}
@end

@implementation MAK4TaskApplet {
 struct mak4_badge_colors _badgeColors;MAK4DockItems *_model;struct mak4_task_art *_theme;
 NSMutableDictionary<NSString *,MAK4TaskButton *> *_buttons;NSMutableDictionary<NSString *,NSImage *> *_icons;
 id _subscription;NSArray<NSButton *> *_taskButtons;uint64_t _themeRevision;struct mak4_task_counts _counts;
}
- (instancetype)initWithAssets:(NSString *)directory model:(MAK4DockItems *)model{
 if((self=[super initWithFrame:NSMakeRect(0,0,0,24)])){
  _badgeColors=mak4_badge_colors(NULL);_theme=mak4_task_art_open(directory.fileSystemRepresentation);
  _assetsDirectory=[directory copy];_model=model;_buttons=[NSMutableDictionary new];_icons=[NSMutableDictionary new];
  _items=@[];_topEdge=YES;_popupEdge=NAN;self.accessibilityRole=NSAccessibilityGroupRole;self.accessibilityLabel=@"Applications";
 }
 return self;
}
- (NSArray *)accessibilityChildren{return self.taskButtons;}
- (NSArray<NSButton *> *)taskButtons{return _taskButtons ?: @[];}
- (NSUInteger)taskCount{return _counts.tasks;}
- (void)setAssetsDirectory:(NSString *)directory{
 if([_assetsDirectory isEqual:directory])return;
 struct mak4_task_art *theme=mak4_task_art_open(directory.fileSystemRepresentation);
 _assetsDirectory=[directory copy];mak4_task_art_close(_theme);_theme=theme;++_themeRevision;[self invalidateIntrinsicContentSize];self.needsLayout=self.needsDisplay=YES;
}
- (BOOL)activeItem:(NSDictionary *)item{return _activePID?(_activePID.intValue>0 && [item[@"pids"] containsObject:_activePID]):[item[@"active"] boolValue];}
- (void)setActivePID:(NSNumber *)pid{
 if(_activePID==pid || [_activePID isEqual:pid])return;_activePID=[pid copy];
 for(NSDictionary *item in _items)_buttons[item[@"id"]].active=[self activeItem:item];self.needsLayout=YES;
}
- (void)setItems:(NSArray<NSDictionary *> *)items{
 if([_items isEqual:items])return;_items=[items copy];_counts=mak4_task_count_items(_items);
 NSMutableSet *keep=[NSMutableSet new];
 for(NSDictionary *item in _items){
  if([item[@"role"] isEqual:@"spacer"])continue;
  NSString *identity=item[@"id"];[keep addObject:identity];MAK4TaskButton *button=_buttons[identity];
  if(!button){
   button=[[MAK4TaskButton alloc] initWithFrame:NSZeroRect];button.identity=identity;button.bordered=NO;button.focusRingType=NSFocusRingTypeNone;
   button.target=self;button.action=@selector(openTask:);__weak MAK4TaskApplet *weak=self;
   button.contextMenu=^NSMenu *{MAK4TaskApplet *o=weak;CGDirectDisplayID did;if(!o)return nil;did=[o.window.screen.deviceDescription[@"NSScreenNumber"] unsignedIntValue];return (did && [o->_model respondsToSelector:@selector(contextMenuForItem:displayID:)])?[o->_model contextMenuForItem:identity displayID:did]:[o->_model contextMenuForItem:identity];};
   button.popupEdge=^CGFloat{MAK4TaskApplet *o=weak;return o?o.popupEdge:NAN;};
   button.topEdge=^BOOL{return weak.topEdge;};_buttons[identity]=button;[self addSubview:button];
  }
  button.badgeText=item[@"badge"];button.badgeColors=_badgeColors;button.active=[self activeItem:item];
  button.toolTip=button.accessibilityLabel=item[@"label"];
  NSImage *icon=[item[@"bundleIdentifier"] isEqual:@"com.apple.finder"]?self.finderIcon:nil;
  if(!icon && !(icon=_icons[identity]) && (icon=sharedFileIcon(item[@"url"])))_icons[identity]=icon;
  button.iconImage=icon;
 }
 for(NSString *identity in [_buttons.allKeys copy])if(![keep containsObject:identity]){
  MAK4TaskButton *r=_buttons[identity];r.enabled=NO;r.target=nil;r.action=NULL;[r removeFromSuperview];
  [_buttons removeObjectForKey:identity];[_icons removeObjectForKey:identity];
 }
 _taskButtons=mak4_task_button_array(_items,_buttons);[self invalidateIntrinsicContentSize];self.needsLayout=YES;
}
- (void)setFinderIcon:(NSImage *)icon{_finderIcon=icon;for(NSDictionary *item in _items)if([item[@"bundleIdentifier"] isEqual:@"com.apple.finder"])_buttons[item[@"id"]].iconImage=icon ?: _icons[item[@"id"]];self.needsDisplay=YES;}
- (void)setColorsFile:(NSString *)path{_colorsFile=[path copy];_badgeColors=mak4_badge_colors(path.fileSystemRepresentation);for(MAK4TaskButton *b in _buttons.allValues){b.badgeColors=_badgeColors;b.needsDisplay=YES;}}
- (void)setRenderingScale:(CGFloat)scale{if(scale!=0 && scale!=1 && scale!=2){fprintf(stderr,"Panel: invalid task applet scale %g\n",(double)scale);return;}if(_renderingScale!=scale){_renderingScale=scale;self.needsLayout=YES;}}
- (void)setTopEdge:(BOOL)top{if(_topEdge!=top){_topEdge=top;[self invalidateIntrinsicContentSize];self.needsLayout=YES;}}
- (void)setLauncherInset:(CGFloat)inset{if(_launcherInset!=inset){_launcherInset=inset;[self invalidateIntrinsicContentSize];self.needsLayout=YES;}}
static BOOL isLauncher(NSDictionary *item){return [item[@"bundleIdentifier"] isEqual:@"com.apple.finder"];}
- (double)launcherSpace{
 if(!_counts.launcher)return 0;
 double height=NSHeight(self.bounds),slot=mak4_task_launcher_width(height,self.launcherInset);
 if(_theme){struct mak4_task_insets insets=mak4_task_art_margins(_theme,_topEdge);double mw=mak4_task_maximum_width(height,insets);slot=fmax(slot,mak4_task_icon_box(mw,height,mw,insets).width);}
 return slot+MAK4_TASK_APPLET_SPACING;
}
- (NSSize)intrinsicContentSize{
 if(!_theme)return NSMakeSize(0,NSHeight(self.bounds));
 struct mak4_task_insets m=mak4_task_art_margins(_theme,_topEdge);double height=NSHeight(self.bounds);
 return NSMakeSize(self.launcherSpace+mak4_task_maximum_width(height,m)*self.taskCount,height);
}
- (CGFloat)minimumContentWidth{
 if(!_theme || NSHeight(self.bounds)<=0)return 0;
 struct mak4_task_insets m=mak4_task_art_margins(_theme,_topEdge);return self.launcherSpace+mak4_task_minimum_width(NSHeight(self.bounds),m)*self.taskCount;
}
- (void)setFrameSize:(NSSize)size{[super setFrameSize:size];[self invalidateIntrinsicContentSize];self.needsLayout=YES;}
- (void)viewDidChangeBackingProperties{[super viewDidChangeBackingProperties];self.needsLayout=YES;}
- (void)layout{
 [super layout];if(!_theme)return;
 struct mak4_task_insets m=mak4_task_art_margins(_theme,_topEdge);double height=NSHeight(self.bounds);if(height<=0)return;
 double width=mak4_task_maximum_width(height,m),x=0,launcherSpace=self.launcherSpace;
 if(self.taskCount)width=fmin(width,fmax(0.0,NSWidth(self.bounds)-launcherSpace)/self.taskCount);
 double scale=self.renderingScale ?: self.window.backingScaleFactor ?: NSScreen.mainScreen.backingScaleFactor;if(scale!=1 && scale!=2)scale=2;
 struct mak4_task_icon icon=mak4_task_icon(width,height,width,m,scale);struct mak4_task_rect box=mak4_task_icon_box(width,height,width,m);
 for(NSDictionary *item in _items){
  MAK4TaskButton *button=_buttons[item[@"id"]];BOOL launcher=isLauncher(item);
  double slotW=launcher?launcherSpace-MAK4_TASK_APPLET_SPACING:width,offset=launcher?(slotW-width)/2:0;
  if(button){
   button.frame=NSMakeRect(x,0,slotW,height);
   unsigned state=launcher?UINT_MAX:(button.active?MAK4_TASK_FOCUS:[item[@"running"] boolValue]?MAK4_TASK_NORMAL:MAK4_TASK_LAUNCHER);
   struct mak4_task_frame_key key={_themeRevision,state,_topEdge,slotW,height,scale};
   if(!mak4_task_frames_match(&button->frames,&key)){
    CGImageRef normal __attribute__((cleanup(releaseImage)))=launcher?NULL:mak4_task_art_image(_theme,_topEdge,state,0,slotW,height,scale);
    CGImageRef hover __attribute__((cleanup(releaseImage)))=launcher?NULL:mak4_task_art_image(_theme,_topEdge,state,1,slotW,height,scale);
    mak4_task_frames_set(&button->frames,&key,normal,hover);button.needsDisplay=YES;
   }
   button.iconBox=NSMakeRect(box.x+offset,box.y,box.width,box.height);button.scale=scale;button.iconRect=NSMakeRect(icon.x+offset,icon.y,icon.size,icon.size);
  }
  x+=launcher?launcherSpace:width;
 }
}
- (void)openTask:(MAK4TaskButton *)button{
 if(_buttons[button.identity]!=button)return;
 MAK4DockAction action=button.dockAction;if(action==MAK4DockActionOpen && self.activateItem){self.activateItem(button.identity);return;}
 __weak MAK4TaskApplet *weak=self;
 [_model performAction:action item:button.identity completion:^(NSError *error){MAK4TaskApplet *o=weak;if(error && o.activationFailed)o.activationFailed(error);}];
}
- (void)start{if(_subscription)return;__weak MAK4TaskApplet *weak=self;_subscription=[_model subscribe:^(NSArray *items,NSUInteger rev){(void)rev;@try{weak.items=items;}@catch(NSException *error){fprintf(stderr,"Panel exception (task applet items): %s\n",error.reason.UTF8String?:"unknown");}}];}
- (void)stop{if(_subscription){[_model unsubscribe:_subscription];_subscription=nil;}}
- (void)dealloc{mak4_task_art_close(_theme);if(_subscription)[_model unsubscribe:_subscription];for(NSButton *b in _buttons.allValues){b.enabled=NO;b.target=nil;b.action=NULL;}}
@end
