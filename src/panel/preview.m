#import "preview.h"
#include <CoreText/CoreText.h>
#include <objc/runtime.h>
#include "../objc.h"
#include "clock-line.h"
#include "clock-renderer.h"
#include "row-geometry.h"
#include "presentation-cache.h"
#include "preview-metrics.h"
#include "../menubar/panel-image.h"
#include "../menubar/panel-geometry.h"
#include "../menubar/surface.h"
#include "../menubar/spaces.h"
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../asset-path.h"

@interface MAK4PanelClockView : NSView { @public struct mak4_clock_renderer *renderer; }
@end
@implementation MAK4PanelClockView
- (NSView *)hitTest:(NSPoint)point{(void)point;return nil;}
- (BOOL)isAccessibilityElement{return NO;}
- (void)drawRect:(NSRect)dirty{if(renderer)mak4_clock_draw(renderer,NSGraphicsContext.currentContext.CGContext,self.bounds,dirty,0);}
@end

@interface MAK4PanelPreview (Metrics)
- (void)resolveGeometry:(struct mak4_preview_geometry *)out width:(double)width height:(double)height;
@end
static void resolveGeometry(void *context,double width,double height,struct mak4_preview_geometry *out){
 [(__bridge MAK4PanelPreview *)context resolveGeometry:out width:width height:height];
}

@implementation MAK4PanelPreview {
 MAK4DockItems *_model;
 MAK4TaskApplet *_tasks;
 NSString *_assets,*_defaultPanelAssets,*_defaultTaskAssets,*_lastImageError;
 struct mak4_panel_insets _margins;
 struct mak4_clock_renderer _clock;
 MAK4PanelClockView *_clockView;
 NSImage *_background;
 NSSize _backgroundSize;
 NSRect _backgroundRect;
 CGFloat _backgroundScale,_clockEnd,_menuStart;
 NSAccessibilityElement *_clockElement;
 struct mak4_clock_label _clockLabel;
 struct mak4_preview_metrics _metrics;
 struct mak4_preview_clock _clockPaint;
 struct mak4_row_cache _row;
 id _subscription,_wakeObserver;
 NSMutableArray *_observers;
 NSTimer *_minute;
 NSUInteger _clockGeneration;
 BOOL _clockDirty,_contentFits,_clockFits,_started;
}
static void panelRequire(BOOL condition,const char *reason){if(!condition)[NSException raise:NSInvalidArgumentException format:@"%s",reason?reason:"Panel error"];}
static void panelCheckedMargins(const char *directory,const char *location,double out[4]){
 char error[1024]={0};
 if(!mak4_panel_margins_err(directory,location,out,error,sizeof error))panelRequire(NO,error[0]?error:"Panel margins error");
}
static NSImage *sharedFinderIcon(NSString *path){
 static NSString *cachedPath;static NSImage *cachedIcon;
 if(cachedIcon && [cachedPath isEqual:path])return cachedIcon;
 cachedIcon=[[NSImage alloc] initWithContentsOfFile:path];cachedPath=[path copy];return cachedIcon;
}
- (instancetype)initWithRoot:(NSString *)root model:(MAK4DockItems *)model{
 if((self=[super initWithFrame:NSMakeRect(0,0,800,24)])){
  char panelDir[PATH_MAX],tasksDir[PATH_MAX],trayDir[PATH_MAX],iconsDir[PATH_MAX];
  mak4_clock_init(&_clock);_model=model;
  _defaultPanelAssets=mak4_asset_dir(root.fileSystemRepresentation,"panel",panelDir,sizeof(panelDir))?@(panelDir):[root stringByAppendingPathComponent:@"assets/panel"];
  _defaultTaskAssets=mak4_asset_dir(root.fileSystemRepresentation,"tasks",tasksDir,sizeof(tasksDir))?@(tasksDir):[root stringByAppendingPathComponent:@"assets/tasks"];
  _assets=_defaultPanelAssets;
  double fixed[4];panelCheckedMargins(_assets.UTF8String,"top",fixed);
  _margins=(struct mak4_panel_insets){(int)lround(fixed[0]),(int)lround(fixed[1]),(int)lround(fixed[2]),(int)lround(fixed[3])};
  if(model){
   _tasks=[[MAK4TaskApplet alloc] initWithAssets:_defaultTaskAssets model:model];
   _tasks.colorsFile=[(mak4_asset_dir(root.fileSystemRepresentation,"tray",trayDir,sizeof(trayDir))?@(trayDir):[root stringByAppendingPathComponent:@"assets/tray"]) stringByAppendingPathComponent:@"colors"];
   _tasks.finderIcon=sharedFinderIcon([(mak4_asset_dir(root.fileSystemRepresentation,"icons",iconsDir,sizeof(iconsDir))?@(iconsDir):[root stringByAppendingPathComponent:@"assets/icons"]) stringByAppendingPathComponent:@"apps/kde/256.png"]);
   _tasks.activationFailed=^(NSError *error){fprintf(stderr,"Panel action: %s\n",error.localizedDescription.UTF8String);};
   [self addSubview:_tasks];_tasks.items=model.items;
  }
  _clockElement=[NSAccessibilityElement new];_clockElement.accessibilityRole=NSAccessibilityStaticTextRole;_clockElement.accessibilityLabel=@"Clock";_clockElement.accessibilityParent=self;
  _clock.enabled=1;mak4_clock_set_font(&_clock,(__bridge CTFontRef)[NSFont menuBarFontOfSize:14]);mak4_clock_set_foreground(&_clock,NSColor.whiteColor.CGColor);
  _clockView=[MAK4PanelClockView new];_clockView->renderer=&_clock;_clockView.wantsLayer=YES;[self addSubview:_clockView];
  _drawsChrome=_drawsBackground=YES;self.accessibilityRole=NSAccessibilityGroupRole;self.accessibilityLabel=@"Panel preview";
 }
 return self;
}
- (MAK4TaskApplet *)taskApplet{return _tasks;}
- (void)setRenderingScale:(CGFloat)scale{NSParameterAssert(scale==0 || scale==1 || scale==2);if(_renderingScale!=scale){_renderingScale=scale;_tasks.renderingScale=scale;self.needsLayout=YES;}}
- (BOOL)contentFits{return _contentFits;}
- (NSArray *)accessibilityChildren{
 struct mak4_space_target target={0};mak4_space_binding(self.window,&target);
 return (target.space && !self.window.onActiveSpace)?@[] : [super accessibilityChildren];
}
- (CGFloat)menuStart{return _menuStart;}
- (NSRect)tasksFrame{return _tasks.superview?_tasks.frame:NSZeroRect;}
- (void)setDrawsChrome:(BOOL)value{_drawsChrome=value;self.drawsBackground=value;[self invalidateIntrinsicContentSize];self.needsLayout=self.needsDisplay=YES;}
- (void)setDrawsBackground:(BOOL)value{if(_drawsBackground!=value){_drawsBackground=value;_background=nil;self.needsLayout=self.needsDisplay=YES;}}
- (void)updateClockStyle{
 NSDictionary *cfg=_surfaceConfiguration;
 double fontSize=fmin(fmax([cfg[@"fontSize"] ?: @14 doubleValue],8.0),32.0);
 NSColor *fg=mak4_surface_color(cfg[@"text"],NSColor.whiteColor);
 mak4_clock_set_font(&_clock,(__bridge CTFontRef)[NSFont menuBarFontOfSize:fontSize]);
 mak4_clock_set_foreground(&_clock,fg.CGColor);mak4_clock_formats_clear(&_clock.formats);mak4_clock_build(&_clock,NAN);[self updateClockDisplay];
}
- (void)setSurfaceConfiguration:(NSDictionary *)value{
 if([_surfaceConfiguration isEqual:value])return;
 NSString *panel=value[@"panelAssets"] ?: _defaultPanelAssets;double fixed[4];
 panelCheckedMargins(panel.UTF8String,[value[@"location"] isEqual:@"bottom"]?"bottom":"top",fixed);
 _tasks.assetsDirectory=value[@"taskAssets"] ?: _defaultTaskAssets;_assets=panel;
 _margins=(struct mak4_panel_insets){(int)lround(fixed[0]),(int)lround(fixed[1]),(int)lround(fixed[2]),(int)lround(fixed[3])};
 _surfaceConfiguration=[value copy];[self updateClockStyle];_metrics.valid=0;_background=nil;[self invalidateIntrinsicContentSize];self.needsLayout=self.needsDisplay=YES;
}
- (void)setMenuEnd:(CGFloat)value{if(_menuEnd!=value){_menuEnd=value;self.needsLayout=YES;}}
- (void)setStatusStart:(CGFloat)value{if(_statusStart!=value){_statusStart=value;self.needsLayout=YES;}}
- (void)setStatusWidth:(CGFloat)value{if(_statusWidth!=value){_statusWidth=value;self.needsLayout=YES;}}
- (struct mak4_row_widths)widths:(const struct mak4_preview_geometry *)geometry{
 double width=NSWidth(self.bounds),left=geometry->content.left,right=width-geometry->content.right;
 struct mak4_row_widths w={0};w.tasks=_tasks.intrinsicContentSize.width;
 if(_drawsChrome)w.clock=_clock.content.width;
 if(_menuEnd>left)w.menu=_menuEnd-left;
 if(_statusWidth>0)w.status=_statusWidth;else if(_statusStart>0 && _statusStart<right)w.status=right-_statusStart;
 return w;
}
- (const struct mak4_row_cache *)row:(const struct mak4_preview_geometry *)geometry{
 return mak4_row_get(&_row,NSWidth(self.bounds)-geometry->content.left-geometry->content.right,[self widths:geometry],_tasks.minimumContentWidth);
}
- (void)setFrameSize:(NSSize)size{[super setFrameSize:size];self.needsLayout=YES;}
- (void)viewDidChangeBackingProperties{[super viewDidChangeBackingProperties];self.needsLayout=YES;}
- (void)resolveGeometry:(struct mak4_preview_geometry *)out width:(double)width height:(double)height{
 struct mak4_panel_config config=mak4_surface_config(_surfaceConfiguration ?: @{});
 config.thickness=(int)lround(height)-(config.floating?2*(int)round(MAK4_PANEL_FLOATING_GAP*config.floatingness):0);
 struct mak4_panel_geometry g=mak4_panel_layout(config,(struct mak4_panel_rect){0,0,(int)lround(width),(int)fmax(900,(int)height*2)},0,_margins,0);
 out->frame=(struct mak4_preview_rect){g.frame.x,g.frame.y,g.frame.w,g.frame.h};
 out->content=(struct mak4_preview_insets){g.content.left,g.content.top,g.content.right,g.content.bottom};
 out->borders=g.borders;
}
- (void)updateClockDisplay{
 if(mak4_preview_clock_changed(&_clockPaint,_clock.time,_clock.date,_clock.content.width,_clock.content.height,_clock.contentHeight,_clock.contentBottom))_clockView.needsDisplay=YES;
}
- (struct mak4_preview_geometry)updateMetrics{
 double width=NSWidth(self.bounds),height=NSHeight(self.bounds);
 struct mak4_preview_geometry g=*mak4_preview_geometry_get(&_metrics,width,height,resolveGeometry,(__bridge void *)self);
 double contentHeight=height-g.content.top-g.content.bottom;
 _clock.contentBottom=g.content.bottom;
 if(_clock.contentHeight!=contentHeight){_clock.contentHeight=contentHeight;mak4_clock_build(&_clock,NAN);}
 [self updateClockDisplay];
 if(_tasks){
  _tasks.launcherInset=g.content.top-g.frame.y;NSSize size=_tasks.frame.size;size.height=g.frame.h;
  if(!NSEqualSizes(size,_tasks.frame.size))[_tasks setFrameSize:size];
 }
 return g;
}
- (NSSize)intrinsicContentSize{
 struct mak4_preview_geometry g=[self updateMetrics];const struct mak4_row_cache *row=[self row:&g];
 return NSMakeSize(ceil(row->required)+g.content.left+g.content.right,NSHeight(self.bounds));
}
- (void)layout{
 [super layout];double width=NSWidth(self.bounds),height=NSHeight(self.bounds);if(width<=0 || height<20)return;
 struct mak4_preview_geometry g=[self updateMetrics];const struct mak4_row_cache *row=[self row:&g];
 struct mak4_row_layout slots=row->layout;
 if(_contentFits && !slots.fits)fputs("Panel tasks no longer fit; controls are withheld until enough width is available.\n",stderr);
 _contentFits=slots.fits;_clockFits=_drawsChrome && row->clock_fits;
 if(_tasks){
  if(_contentFits){
   if(!_tasks.superview)[self addSubview:_tasks];
   NSRect f=NSMakeRect(g.content.left+slots.tasks.x,height-g.frame.y-g.frame.h,slots.tasks.width,g.frame.h);
   if(!NSEqualRects(f,_tasks.frame))_tasks.frame=f;
  }else [_tasks removeFromSuperview];
 }
 _clockEnd=g.content.right;
 CGFloat menuStart=g.content.left+(slots.fits?(slots.menu.width>0?slots.menu.x:slots.tasks.width>0?slots.tasks.x+slots.tasks.width+4:0):0);
 if(_menuStart!=menuStart){_menuStart=menuStart;if(self.trayChanged)dispatch_async(dispatch_get_main_queue(),self.trayChanged);}
 NSRect bgRect=NSMakeRect(g.frame.x,height-g.frame.y-g.frame.h,g.frame.w,g.frame.h);
 BOOL redraw=!NSEqualRects(bgRect,_backgroundRect);_backgroundRect=bgRect;
 CGFloat trayRight=width-g.content.right-(_clockFits?_clock.content.width+4:0);
 if(trayRight!=_trayRight){_trayRight=trayRight;if(self.trayChanged)dispatch_async(dispatch_get_main_queue(),self.trayChanged);}
 _clockElement.accessibilityValue=mak4_panel_clock_label(&_clockLabel,_clock.dateText,_clock.timeText);
 _clockElement.accessibilityFrameInParentSpace=mak4_clock_content_frame(&_clock,self.bounds,_clockEnd);
 NSRect clockFrame=NSMakeRect(width-_clockEnd-_clock.content.width,0,_clock.content.width,height);
 if(!NSEqualRects(_clockView.frame,clockFrame))_clockView.frame=clockFrame;
 if(_clockFits){if(!_clockView.superview)[self addSubview:_clockView];}else [_clockView removeFromSuperview];
 CGFloat scale=self.renderingScale ?: self.window.backingScaleFactor ?: NSScreen.mainScreen.backingScaleFactor;
 if(scale!=1 && scale!=2)scale=2;
 if(_drawsBackground && (!_background || !NSEqualSizes(_backgroundSize,self.bounds.size) || _backgroundScale!=scale)){
  char error[1024];CGImageRef image=mak4_panel_image(_assets.UTF8String,"top",g.borders,g.frame.w,g.frame.h,scale,error,sizeof(error));
  if(!image){
   NSString *message=[NSString stringWithUTF8String:error];
   if(![_lastImageError isEqual:message])fprintf(stderr,"Panel artwork: %s\n",error);
   _lastImageError=message;_background=nil;[_tasks removeFromSuperview];_contentFits=_clockFits=NO;[_clockView removeFromSuperview];self.accessibilityChildren=@[];self.needsDisplay=YES;return;
  }
  _lastImageError=nil;_background=[[NSImage alloc] initWithCGImage:image size:_backgroundRect.size];CGImageRelease(image);
  _backgroundSize=self.bounds.size;_backgroundScale=scale;redraw=YES;
 }
 NSMutableArray *children=[NSMutableArray new];if(_contentFits && _tasks)[children addObject:_tasks];if(_clockFits)[children addObject:_clockElement];self.accessibilityChildren=children;
 if(redraw)self.needsDisplay=YES;
}
- (BOOL)acceptsFirstMouse:(NSEvent *)event{(void)event;return YES;}
- (BOOL)wantsUpdateLayer{return !_drawsBackground;}
- (void)updateLayer{if(self.layer.contents)self.layer.contents=nil;if(self.layer.backgroundColor)self.layer.backgroundColor=nil;}
- (void)drawRect:(NSRect)dirty{(void)dirty;[_background drawInRect:_backgroundRect fromRect:NSZeroRect operation:NSCompositingOperationSourceOver fraction:1];}
- (void)scheduleMinute{
 [_minute invalidate];_minute=nil;if(!_started)return;
 __weak MAK4PanelPreview *weak=self;
 _minute=[NSTimer timerWithTimeInterval:fmax(.05,60-fmod(NSDate.date.timeIntervalSince1970,60)) repeats:NO block:^(NSTimer *timer){(void)timer;[weak clockChanged];}];
 [NSRunLoop.mainRunLoop addTimer:_minute forMode:NSRunLoopCommonModes];
}
- (void)clockChanged{mak4_clock_build(&_clock,NAN);[self updateClockDisplay];[self invalidateIntrinsicContentSize];self.needsLayout=YES;[self scheduleMinute];}
- (void)clockPreferencesChanged{
 if(_clockDirty || !_started)return;
 _clockDirty=YES;NSUInteger generation=_clockGeneration;__weak MAK4PanelPreview *weak=self;
 dispatch_async(dispatch_get_main_queue(),^{
  MAK4PanelPreview *owner=weak;if(!owner || owner->_clockGeneration!=generation)return;
  owner->_clockDirty=NO;if(owner->_started){mak4_clock_formats_clear(&owner->_clock.formats);[owner clockChanged];}
 });
}
- (void)start{
 if(_started)return;_started=YES;__weak MAK4PanelPreview *weak=self;
 if(_model)_subscription=[_model subscribe:^(NSArray *items,NSUInteger generation){(void)generation;MAK4PanelPreview *owner=weak;if(owner){owner->_tasks.items=items;owner.needsLayout=YES;}}];
 _observers=[NSMutableArray new];
 for(NSString *name in @[NSCurrentLocaleDidChangeNotification,NSSystemTimeZoneDidChangeNotification,NSSystemClockDidChangeNotification])
  [_observers addObject:[NSNotificationCenter.defaultCenter addObserverForName:name object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *note){(void)note;[weak clockPreferencesChanged];}]];
 _wakeObserver=[NSWorkspace.sharedWorkspace.notificationCenter addObserverForName:NSWorkspaceDidWakeNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *note){(void)note;[weak clockPreferencesChanged];}];
 [self clockChanged];
}
- (void)stopObservers{
 if(_subscription){[_model unsubscribe:_subscription];_subscription=nil;}[_minute invalidate];_minute=nil;
 for(id observer in _observers)[NSNotificationCenter.defaultCenter removeObserver:observer];_observers=nil;
 if(_wakeObserver){[NSWorkspace.sharedWorkspace.notificationCenter removeObserver:_wakeObserver];_wakeObserver=nil;}
}
- (void)stop{_started=NO;++_clockGeneration;_clockDirty=NO;[self stopObservers];}
- (void)dealloc{mak4_clock_destroy(&_clock);mak4_panel_clock_label_clear(&_clockLabel);mak4_preview_clock_clear(&_clockPaint);[self stopObservers];}
@end

void runUntilStopped(double duration){
 static const int sigs[3]={SIGINT,SIGTERM,SIGHUP};void (*old[3])(int);dispatch_source_t srcs[3];
 void (^stop)(void)=^{
  [NSApp stop:nil];
  [NSApp postEvent:[NSEvent otherEventWithType:NSEventTypeApplicationDefined location:NSZeroPoint modifierFlags:0 timestamp:0 windowNumber:0 context:nil subtype:0 data1:0 data2:0] atStart:NO];
 };
 for(int i=0;i<3;i++){old[i]=signal(sigs[i],SIG_IGN);srcs[i]=dispatch_source_create(DISPATCH_SOURCE_TYPE_SIGNAL,sigs[i],0,dispatch_get_main_queue());dispatch_source_set_event_handler(srcs[i],stop);dispatch_resume(srcs[i]);}
 NSTimer *expiry=nil;
 if(duration>0){expiry=[NSTimer timerWithTimeInterval:duration repeats:NO block:^(NSTimer *timer){(void)timer;stop();}];[NSRunLoop.mainRunLoop addTimer:expiry forMode:NSRunLoopCommonModes];}
 [NSApp run];[expiry invalidate];
 for(int i=0;i<3;i++){dispatch_source_cancel(srcs[i]);signal(sigs[i],old[i]);}
}

int runPanelPreview(NSString *root,int height,double duration){
 panelRequire(height>=20 && height<=256,"Preview height must be 20..256 points");
 [NSApplication sharedApplication];[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
 NSScreen *screen=NSScreen.mainScreen;panelRequire(screen!=nil,"No display available");
 NSRect visible=screen.visibleFrame;
 MAK4DockItems *model=[MAK4DockItems new];MAK4PanelPreview *view=[[MAK4PanelPreview alloc] initWithRoot:root model:model];
 NSRect frame=NSMakeRect(NSMinX(visible),NSMaxY(visible)-height,NSWidth(visible),height);
 NSPanel *window=[[NSPanel alloc] initWithContentRect:frame styleMask:NSWindowStyleMaskBorderless|NSWindowStyleMaskNonactivatingPanel backing:NSBackingStoreBuffered defer:NO];
 window.releasedWhenClosed=window.hidesOnDeactivate=window.opaque=window.hasShadow=NO;
 window.backgroundColor=NSColor.clearColor;window.level=NSFloatingWindowLevel;
 window.collectionBehavior=NSWindowCollectionBehaviorMoveToActiveSpace|NSWindowCollectionBehaviorFullScreenAuxiliary|NSWindowCollectionBehaviorStationary|NSWindowCollectionBehaviorIgnoresCycle;
 window.contentView=view;[view start];[view layoutSubtreeIfNeeded];
 if(!view.contentFits){[view stop];[window close];fputs("Panel tasks do not fit this display at the requested height. Try a smaller height.\n",stderr);return 1;}
 NSNumber *display=screen.deviceDescription[@"NSScreenNumber"];
 id observer=[NSNotificationCenter.defaultCenter addObserverForName:NSApplicationDidChangeScreenParametersNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *note){
  (void)note;NSScreen *target=nil;for(NSScreen *cand in NSScreen.screens)if([cand.deviceDescription[@"NSScreenNumber"] isEqual:display]){target=cand;break;}
  target=target ?: NSScreen.mainScreen;if(!target)return;
  NSRect area=target.visibleFrame;[window setFrame:NSMakeRect(NSMinX(area),NSMaxY(area)-height,NSWidth(area),height) display:YES];view.needsLayout=YES;
 }];
 [window orderFrontRegardless];
 fputs("KDE task/clock preview is running below the native menu bar.\nClick an app to open/reopen; Command-click a file target to reveal it in Finder.\nStop with Ctrl-C in this terminal. Native Dock/menu/status services remain active.\n",stderr);
 runUntilStopped(duration);[NSNotificationCenter.defaultCenter removeObserver:observer];
 [view stop];[window orderOut:nil];[window close];mak4_panel_cache_clear();return 0;
}
