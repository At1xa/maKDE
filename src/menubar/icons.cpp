// Oxygen status icons in the menu bar, as Plasma's system tray draws them with the
// Oxygen look-and-feel: oxygen-icons' symbolic applet icons in the Oxygen Plasma
// theme's colours (assets/build-tray.sh), chosen by Plasma's own rules (plasma-pa,
// plasma-nm, bluedevil, powerdevil, mpris; the keyboard layout as its text label;
// the tray expander for Control Center). One library, loaded into two processes:
//   ControlCenter        sound, wifi, bluetooth, battery, nowplaying, controlcenter
//   TextInputMenuAgent   keyboard
// The state each icon shows is tracked here from the system's own events (CoreAudio
// listeners, power-source notifications, a private CoreWLAN client and ControlCenter's
// own Wi-Fi delegate callbacks, IOBluetooth
// power and MediaRemote playback notifications), never by watching Apple's icon.
// Owned views replace native icon renderers through NSStatusItem.view. The
// original view is detached and retained only for off restoration.
// In TextInputMenuAgent,
// -[TIMPrivate titleImage], where Apple renders the input-source image, answers
// with Oxygen's instead. Nothing polls; an event only touches a layer when the
// icon actually changes.
#include "../dock/port.hpp"
#include "wifi-events.hpp"
#include "../panel/clock-renderer.hpp"
#include "../panel/icon-highlight.hpp"
#include <Carbon/Carbon.h>
#include <CoreAudio/CoreAudio.h>
#include <CoreText/CoreText.h>
#include <IOKit/ps/IOPSKeys.h>
#include <IOKit/ps/IOPowerSources.h>
#include <atomic>
#include <dispatch/dispatch.h>
#include <notify.h>
#include <unordered_set>
#include "status-activation.hpp"
#include "battery-icon.h"

namespace {
enum Kind { Sound, Wifi, Bluetooth, Battery, NowPlaying, ControlCenter, Keyboard, Clock, KindCount };
// name (CLI), ControlCenter's status item autosave name
const char *names[KindCount] = {"sound", "wifi", "bluetooth", "battery", "nowplaying", "controlcenter", "keyboard", "clock"};
const char *autosaves[KindCount] = {"Sound", "WiFi", "Bluetooth", "Battery", "NowPlaying", "BentoBox", nullptr, "Clock"};
struct Item {
  bool on = false;            // wanted (set) in this process
  bool hovered = false;
  id tracking = nil, trackingView = nil;
  id window = nil, host = nil, overlay = nil;
  id nativeView=nil;
  double nativePadding=0;
  std::string icon, label;    // what it shows now
  bool panelDrawn = false;    // the panel draws it from state; this view only takes presses
};
Item items[KindCount];
std::string assets;
statusActivation::Bridge activation;
// For list: Apple renders skipped (SwiftUI layouts, input-source images), icon changes shown.
struct { unsigned long skipped = 0, shown = 0; } counts;
bool controlCenter = false, inputAgent = false;

// --- artwork ----------------------------------------------------------------
// assets/oxygen-tray/NAME/{22,44}.png (Oxygen's 22 px design at 1x and 2x), decoded
// once each. Labels take the theme's text colour (assets/oxygen-tray/colors), as
// Plasma draws them on its panel.
std::map<std::string, CGImageRef> icons;
CGImageRef iconImage(const std::string &name, bool retina,bool hovered=false) {
  auto key = name + (retina ? "@2" : "@1")+(hovered?"-active":"");
  auto it = icons.find(key);
  if (it != icons.end()) return it->second;
  CGImageRef image = nullptr;
  if(hovered){
    CGImageRef source=iconImage(name,retina);if(!source)return nullptr;
    size_t width=CGImageGetWidth(source),height=CGImageGetHeight(source);
    auto space=CGColorSpaceCreateDeviceRGB();
    auto context=CGBitmapContextCreate(nullptr,width,height,8,width*4,space,kCGImageAlphaPremultipliedLast);
    CGColorSpaceRelease(space);if(!context)return source;
    CGContextDrawImage(context,CGRectMake(0,0,width,height),source);
    kirigamiIcon::highlight((uint8_t *)CGBitmapContextGetData(context),width*height);
    image=CGBitmapContextCreateImage(context);CGContextRelease(context);
    return icons[key]=image;
  }
  for (auto size : retina ? std::vector<int>{44, 22} : std::vector<int>{22, 44})
    try { image = loadImage(assets + "/" + name + "/" + std::to_string(size) + ".png"); break; } catch (...) {}
  return icons[key] = image;
}
CGColorRef textColor = nullptr;
void clearIcons() {
  for (auto &[k, v] : icons) if (v) CGImageRelease(v);
  icons.clear();
  if (textColor) CGColorRelease(textColor);
  textColor = nullptr;
}
CGColorRef labelColor() {
  if (textColor) return textColor;
  int r = 230, g = 231, b = 232; // Oxygen's [Colors:Window] ForegroundNormal
  std::ifstream in(assets + "/colors");
  for (std::string line; std::getline(in, line);) sscanf(line.c_str(), "text=%d,%d,%d", &r, &g, &b);
  return textColor = CGColorCreateSRGB(r / 255.0, g / 255.0, b / 255.0, 1);
}

// The icon (22 pt) with an optional label before it, centred in w x h points; a
// label alone (the keyboard layout) when there is no icon.
void drawGroup(CGContextRef ctx, double w, double h, CGImageRef icon, const std::string &label) {
  const double side = 22, gap = 3;
  CTLineRef line = nullptr;
  double textWidth = 0;
  if (!label.empty()) {
    auto font = CTFontCreateUIFontForLanguage(kCTFontUIFontSystem, 13, nullptr);
    const void *keys[] = {kCTFontAttributeName, kCTForegroundColorAttributeName};
    const void *values[] = {font, labelColor()};
    auto attrs = CFDictionaryCreate(nullptr, keys, values, 2, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    auto string = CFStringCreateWithCString(nullptr, label.c_str(), kCFStringEncodingUTF8);
    auto attributed = CFAttributedStringCreate(nullptr, string, attrs);
    line = CTLineCreateWithAttributedString(attributed);
    textWidth = CTLineGetTypographicBounds(line, nullptr, nullptr, nullptr);
    CFRelease(attributed); CFRelease(string); CFRelease(attrs); CFRelease(font);
  }
  double total = (icon ? side : 0) + (line ? textWidth + (icon ? gap : 0) : 0), x = std::round((w - total) / 2);
  if (line) {
    CGFloat ascent, descent;
    CTLineGetTypographicBounds(line, &ascent, &descent, nullptr);
    CGContextSetTextPosition(ctx, x, std::round((h - ascent + descent) / 2));
    CTLineDraw(line, ctx);
    CFRelease(line);
    x += textWidth + gap;
  }
  if (icon) {
    CGContextSetInterpolationQuality(ctx, kCGInterpolationHigh);
    CGContextDrawImage(ctx, CGRectMake(x, std::round((h - side) / 2), side, side), icon);
  }
}

// --- clock: Plasma's Digital Clock in the native Clock slot ---------------------
// The shared KDE renderer (panel/clock-renderer.hpp, DigitalClock.qml rules) draws
// into the owned view; the original renderer is detached and the replacement consumes clicks
// without an action. The slot length becomes the KDE content width plus Plasma's
// applet spacing (4, containments/panel main.qml) and the thin panel's right content
// inset (1), so WindowServer re-flows every other owner's slot around it.
panelClock::Renderer clockState;
double clockLength = 0, originalClockLength = 0;
dispatch_source_t clockTimer = nullptr;
std::vector<id> clockObservers;
void clockBuild(double height) {
  if (!clockState.font) { // the menu-bar font family at 14 pt, as the panel's clock
    CTFontRef menu = CTFontCreateUIFontForLanguage(kCTFontUIFontMenuTitle, 14, nullptr);
    clockState.setFont(menu); CFRelease(menu);
  }
  clockState.setForeground(labelColor());
  clockState.enabled = true;
  // Thin attached panel: Plasma's applet inset is (thickness - 22) / 2 = 1 on each side.
  clockState.contentHeight = height - 2; clockState.contentBottom = 1;
  clockState.build();
}
void clockResize() {
  auto &item = items[Clock];
  id status = item.window ? msg(item.window, "statusItem") : nil;
  if (!status || clockState.content.width <= 0) return;
  double length = std::ceil(clockState.content.width) + 4 + 1;
  if (length == clockLength) return;
  if (!clockLength) originalClockLength = msg<double>(status, "length");
  clockLength = length;
  msg<void>(status, "setLength:", length);
}
void clockRefresh();
void clockSchedule() {
  if (!clockTimer) {
    clockTimer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, dispatch_get_main_queue());
    dispatch_source_set_event_handler(clockTimer, ^{ clockRefresh(); });
    dispatch_resume(clockTimer);
  }
  // One shot to the next minute (DigitalClock.qml's Timer capped at the minute, 431-435).
  double now = CFAbsoluteTimeGetCurrent() + kCFAbsoluteTimeIntervalSince1970;
  double next = (std::floor(now / 60) + 1) * 60 - now;
  dispatch_source_set_timer(clockTimer, dispatch_time(DISPATCH_TIME_NOW, (int64_t)(next * NSEC_PER_SEC)), DISPATCH_TIME_FOREVER, NSEC_PER_SEC / 2);
}
void clockRefresh() {
  auto &item = items[Clock];
  if (!item.on || !item.overlay) return;
  double height = msg<CGRect>(item.overlay, "bounds").size.height;
  clockBuild(height > 0 ? height : 24);
  clockResize();
  msg<void>(item.overlay, "setNeedsDisplay:", true);
  clockSchedule();
}
void trackClock(bool start) {
  id center = msg(cls("NSNotificationCenter"), "defaultCenter");
  id workspace = msg(msg(cls("NSWorkspace"), "sharedWorkspace"), "notificationCenter");
  for (id observer : clockObservers) {
    msg<void>(center, "removeObserver:", observer);msg<void>(workspace, "removeObserver:", observer);
    msg<void>(observer, "release");
  }
  clockObservers.clear();
  if (clockTimer) { dispatch_source_cancel(clockTimer); clockTimer = nullptr; }
  if (!start) {
    auto &item = items[Clock];
    id status = item.window ? msg(item.window, "statusItem") : nil;
    if (status && clockLength) msg<void>(status, "setLength:", originalClockLength);
    clockLength = originalClockLength = 0;
    clockState.clear(); clockState.setFont(nullptr); clockState.setForeground(nullptr);panelClock::dateFormats().clear();
    return;
  }
  void (^changed)(id) = ^(id) { panelClock::dateFormats().clear();clockRefresh(); };
  for (const char *name : {"NSSystemClockDidChangeNotification", "NSSystemTimeZoneDidChangeNotification", "NSCurrentLocaleDidChangeNotification"})
    clockObservers.push_back(msg(msg(center, "addObserverForName:object:queue:usingBlock:", str(name), nil, msg(cls("NSOperationQueue"), "mainQueue"), changed), "retain"));
  clockObservers.push_back(msg(msg(workspace, "addObserverForName:object:queue:usingBlock:", str("NSWorkspaceDidWakeNotification"), nil, msg(cls("NSOperationQueue"), "mainQueue"), changed), "retain"));
  clockRefresh();
}
void drawClock(CGContextRef ctx, double w, double h) {
  if (clockState.contentHeight != h - 2) clockBuild(h);
  clockState.draw(ctx, CGRectMake(0, 0, w, h), CGRectMake(0, 0, w, h), 1);
}

// --- ControlCenter: the overlay view ------------------------------------------
// The clock consumes clicks without an action; other overlays forward input to
// Apple's view. Artwork is drawn as layer
// contents (updateLayer), and through drawRect: when AppKit snapshots the item for
// the menu bars of other displays.
Class overlayClass = nil;
Item *itemOf(id overlay) {
  for (auto &item : items) if (item.overlay == overlay) return &item;
  return nullptr;
}
void hoverEntered(id self,SEL,id){if(auto item=itemOf(self)){item->hovered=true;msg<void>(self,"setNeedsDisplay:",true);}}
void hoverExited(id self,SEL,id){if(auto item=itemOf(self)){item->hovered=false;msg<void>(self,"setNeedsDisplay:",true);}}
void updateTracking(id self,SEL selector){
  objc_super parent{self,class_getSuperclass(overlayClass)};
  ((void(*)(objc_super *,SEL))objc_msgSendSuper)(&parent,selector);
  auto item=itemOf(self);if(!item || item==&items[Clock])return;
  if(item->tracking){msg<void>(item->trackingView,"removeTrackingArea:",item->tracking);msg<void>(item->tracking,"release");}
  if(item->trackingView)msg<void>(item->trackingView,"release");
  // The owned view itself fills the KDE cell. Keeping the area on this view
  // lets AppKit carry it across native/host parents and update its visible rect.
  id surface=self;
  item->trackingView=msg(surface,"retain");
  // NSTrackingMouseEnteredAndExited | ActiveAlways | InVisibleRect.
  item->tracking=msg(msg(cls("NSTrackingArea"),"alloc"),"initWithRect:options:owner:userInfo:",CGRectZero,0x281UL,self,(id)nil);
  msg<void>(surface,"addTrackingArea:",item->tracking);
  id window=msg(self,"window");bool inside=false;
  if(window && msg<bool>(window,"isVisible") && msg<bool>(window,"isOnActiveSpace")){
    CGPoint point=msg<CGPoint>(window,"convertPointFromScreen:",msg<CGPoint>(cls("NSEvent"),"mouseLocation"));
    point=msg<CGPoint>(self,"convertPoint:fromView:",point,(id)nil);
    inside=CGRectContainsPoint(msg<CGRect>(self,"visibleRect"),point);
  }
  if(item->hovered!=inside){item->hovered=inside;msg<void>(self,"setNeedsDisplay:",true);}
}
void movedToWindow(id self,SEL selector){
  objc_super parent{self,class_getSuperclass(overlayClass)};
  ((void(*)(objc_super *,SEL))objc_msgSendSuper)(&parent,selector);
  updateTracking(self,sel_registerName("updateTrackingAreas"));
}
struct Composite { CGImageRef image = nullptr; std::string key; };
Composite composites[KindCount];
void releaseComposite(Kind k) { if (composites[k].image) CGImageRelease(composites[k].image); composites[k] = {}; }
bool expanderExpanded=false;
id expanderWindow=nil,expanderObserver=nil;
// ExpanderArrow.qml: both icons rotate by 180 degrees and cross-fade, using
// RotationAnimation/NumberAnimation's linear easing and Units.shortDuration (100 ms in
// Kirigami platform/units.cpp). The phase runs from 0 (collapsed) to 1 (expanded) and is set
// on the layers frame by frame: a windowless overlay has no render context in which Core
// Animation could run it, and each step redraws the item.
double expanderPhase=0;
dispatch_source_t expanderTimer=nullptr;
uint64_t expanderLast=0;
void expanderLayers(){
  auto &item=items[ControlCenter];id layer=item.overlay?msg(item.overlay,"layer"):nil;
  id layers=layer?msg(layer,"sublayers"):nil;if(msg<unsigned long>(layers,"count")!=2)return;
  msg<void>(cls("CATransaction"),"begin");msg<void>(cls("CATransaction"),"setDisableActions:",true);
  for(unsigned long index=0;index<2;++index){
    id glyph=msg(layers,"objectAtIndex:",index);
    double rotation=index?(expanderPhase-1)*M_PI:expanderPhase*M_PI;
    msg<void>(glyph,"setValue:forKeyPath:",msg(cls("NSNumber"),"numberWithDouble:",rotation),str("transform.rotation"));
    msg<void>(glyph,"setOpacity:",float(index?expanderPhase:1-expanderPhase));
  }
  msg<void>(cls("CATransaction"),"commit");
  msg<void>(item.overlay,"setNeedsDisplay:",true);
}
void expanderStep(){
  uint64_t now=clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
  double step=(now-expanderLast)/1e9/0.1,target=expanderExpanded?1:0;
  expanderLast=now;
  expanderPhase=target>expanderPhase?std::min(target,expanderPhase+step):std::max(target,expanderPhase-step);
  expanderLayers();
  if(expanderPhase==target && expanderTimer){dispatch_source_cancel(expanderTimer);expanderTimer=nullptr;}
}
void expanderState(bool expanded){
  if(expanderExpanded==expanded)return;expanderExpanded=expanded;
  if(expanderTimer)return;
  expanderLast=clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
  expanderTimer=dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER,0,0,dispatch_get_main_queue());
  dispatch_source_set_timer(expanderTimer,dispatch_time(DISPATCH_TIME_NOW,NSEC_PER_SEC/60),NSEC_PER_SEC/60,NSEC_PER_SEC/600);
  dispatch_source_set_event_handler(expanderTimer,^{expanderStep();});
  dispatch_resume(expanderTimer);
}

bool wantsUpdateLayer(id, SEL) { return true; }
id hitTest(id self, SEL, CGPoint point) {
  Item *item=itemOf(self);if(!item)return nil;
  CGPoint local=msg<CGPoint>(self,"convertPoint:fromView:",point,msg(self,"superview"));
  if(!CGRectContainsPoint(msg<CGRect>(self,"bounds"),local))return nil;
  // The same overlay bounds drive InVisibleRect hover tracking and click routing.
  // Returning nil let SwiftUI's independent hit testing reject highlighted pixels.
  return self;
}
void inertClockMouse(id,SEL,id) {}
bool acceptsFirstMouse(id,SEL,id){return true;}
bool ownTrayView(id,SEL){return true;}
bool pressItem(id self){
  auto item=itemOf(self);if(!item || item==&items[Clock])return false;
  id nativeItem=msg(item->window,"statusItem");
  return activation.press(nativeItem);
}
void pressMouse(id self,SEL,id){pressItem(self);}
bool accessibilityPress(id self,SEL){return pressItem(self);}
id accessibilityRole(id,SEL){return str("AXButton");}
id accessibilityLabel(id self,SEL){auto item=itemOf(self);return item?str(names[item-items]):nil;}
void updateLayer(id self, SEL) {
  Item *item = itemOf(self);
  id layer = msg(self, "layer");
  if (!item || !layer) return;
  auto k = Kind(item - items);
  double scale = item->window ? msg<double>(item->window, "backingScaleFactor") : 2;
  CGImageRef icon = k == Clock ? nullptr : iconImage(item->icon, scale > 1,item->hovered);
  if(k==ControlCenter){
    id layers=msg(layer,"sublayers");
    bool fresh=msg<unsigned long>(layers,"count")!=2;
    if(fresh){id glyphs[]={msg(cls("CALayer"),"layer"),msg(cls("CALayer"),"layer")};msg<void>(layer,"setSublayers:",msg(cls("NSArray"),"arrayWithObjects:count:",glyphs,2UL));layers=msg(layer,"sublayers");}
    CGSize size=msg<CGRect>(self,"bounds").size;
    msg<void>(cls("CATransaction"),"begin");msg<void>(cls("CATransaction"),"setDisableActions:",true);
    for(unsigned long index=0;index<2;++index){
      id glyph=msg(layers,"objectAtIndex:",index);
      CGImageRef arrow=iconImage(index?"arrow-up":"arrow-down",scale>1,item->hovered);
      msg<void>(glyph,"setContents:",(id)arrow);msg<void>(glyph,"setBounds:",CGRectMake(0,0,22,22));
      msg<void>(glyph,"setPosition:",CGPointMake(size.width/2,size.height/2));
      msg<void>(glyph,"setContentsScale:",arrow?CGImageGetWidth(arrow)/22.:scale);
      if(fresh){
        msg<void>(glyph,"setValue:forKeyPath:",msg(cls("NSNumber"),"numberWithDouble:",index?(expanderPhase-1)*M_PI:expanderPhase*M_PI),str("transform.rotation"));
        msg<void>(glyph,"setOpacity:",float(index?expanderPhase:1-expanderPhase));
      }
    }
    msg<void>(cls("CATransaction"),"commit");return;
  }
  if (k != Clock && item->label.empty()) { // the PNG itself, 22 pt, no drawing
    msg<void>(layer, "setContents:", (id)icon);
    msg<void>(layer, "setContentsGravity:", str("center"));
    msg<void>(layer, "setContentsScale:", icon ? CGImageGetWidth(icon) / 22.0 : scale);
    return;
  }
  auto size = msg<CGRect>(self, "bounds").size;
  auto key = (k == Clock ? "clock" + std::to_string(clockState.lastMinute) : item->icon) + (item->hovered?"-active":"") + "|" + item->label + "|" + std::to_string(size.width) + "x" +
             std::to_string(size.height) + "@" + std::to_string(scale);
  auto &c = composites[k];
  if (c.key != key) {
    releaseComposite(k);
    size_t w = std::max<size_t>(1, std::ceil(size.width * scale)), h = std::max<size_t>(1, std::ceil(size.height * scale));
    auto space = CGColorSpaceCreateDeviceRGB();
    auto ctx = CGBitmapContextCreate(nullptr, w, h, 8, 0, space, kCGImageAlphaPremultipliedLast);
    CGColorSpaceRelease(space);
    if (!ctx) return;
    CGContextScaleCTM(ctx, scale, scale);
    if (k == Clock) drawClock(ctx, size.width, size.height);
    else drawGroup(ctx, size.width, size.height, icon, item->label);
    c.image = CGBitmapContextCreateImage(ctx); c.key = key;
    CGContextRelease(ctx);
  }
  msg<void>(layer, "setContents:", (id)c.image);
  msg<void>(layer, "setContentsGravity:", str("resize"));
  msg<void>(layer, "setContentsScale:", scale);
}
void drawRect(id self, SEL, CGRect) {
  Item *item = itemOf(self);
  id context = msg(cls("NSGraphicsContext"), "currentContext");
  if (!item || !context) return;
  auto ctx = msg<CGContextRef>(context, "CGContext");
  auto size = msg<CGRect>(self, "bounds").size;
  if (item == &items[Clock]) drawClock(ctx, size.width, size.height);
  else drawGroup(ctx, size.width, size.height, iconImage(item==&items[ControlCenter] && expanderExpanded?"arrow-up":item->icon, true,item->hovered), item->label);
}

// The applet the panel draws from system state instead of this view (tray-applets.c).
id trayApplet(id self,SEL){
  auto item=itemOf(self);
  return item==&items[Battery]?(id)CFSTR("battery"):nil;
}
void track(Kind k, bool start);
void panelDraws(id self,SEL,BOOL drawn){
  auto item=itemOf(self);if(!item || item->panelDrawn==bool(drawn))return;
  item->panelDrawn=drawn;
  if(drawn){track(Kind(item-items),false);return;}
  item->icon.clear();track(Kind(item-items),true);msg<void>(self,"setNeedsDisplay:",true);
}
void makeClasses() {
  if (overlayClass) return;
  char name[64];
  // A rebuilt runtime is another image in the same process: its classes need their own names.
  snprintf(name, sizeof name, "MAK4StatusIcon_%lx", (unsigned long)(uintptr_t)&makeClasses);
  overlayClass = objc_allocateClassPair(objc_getClass("NSView"), name, 0);
  class_addMethod(overlayClass, sel_registerName("wantsUpdateLayer"), (IMP)wantsUpdateLayer, "B@:");
  class_addMethod(overlayClass, sel_registerName("mak4WindowlessTrayView"), (IMP)ownTrayView, "B16@0:8");
  class_addMethod(overlayClass, sel_registerName("updateLayer"), (IMP)updateLayer, "v@:");
  class_addMethod(overlayClass, sel_registerName("drawRect:"), (IMP)drawRect, "v@:{CGRect={CGPoint=dd}{CGSize=dd}}");
  class_addMethod(overlayClass, sel_registerName("updateTrackingAreas"),(IMP)updateTracking,"v@:");
  class_addMethod(overlayClass, sel_registerName("viewDidMoveToWindow"),(IMP)movedToWindow,"v@:");
  class_addMethod(overlayClass, sel_registerName("mouseEntered:"),(IMP)hoverEntered,"v@:@");
  class_addMethod(overlayClass, sel_registerName("mouseExited:"),(IMP)hoverExited,"v@:@");
  class_addMethod(overlayClass, sel_registerName("hitTest:"), (IMP)hitTest, "@@:{CGPoint=dd}");
  for(const char *selector:{"mouseDown:","mouseUp:","rightMouseDown:","rightMouseUp:"})
    class_addMethod(overlayClass,sel_registerName(selector),(IMP)inertClockMouse,"v@:@");
  class_replaceMethod(overlayClass,sel_registerName("mouseDown:"),(IMP)pressMouse,"v@:@");
  class_replaceMethod(overlayClass,sel_registerName("mouseUp:"),(IMP)pressMouse,"v@:@");
  class_addMethod(overlayClass,sel_registerName("acceptsFirstMouse:"),(IMP)acceptsFirstMouse,"B@:@");
  class_addMethod(overlayClass,sel_registerName("mak4OwnTrayView"),(IMP)ownTrayView,"B16@0:8");
  class_addMethod(overlayClass,sel_registerName("mak4TrayApplet"),(IMP)trayApplet,"@16@0:8");
  class_addMethod(overlayClass,sel_registerName("mak4PanelDraws:"),(IMP)panelDraws,"v20@0:8B16");
  class_addMethod(overlayClass,sel_registerName("accessibilityPerformPress"),(IMP)accessibilityPress,"B@:");
  class_addMethod(overlayClass,sel_registerName("accessibilityRole"),(IMP)accessibilityRole,"@@:");
  class_addMethod(overlayClass,sel_registerName("isAccessibilityElement"),(IMP)ownTrayView,"B16@0:8");
  class_addMethod(overlayClass,sel_registerName("accessibilityLabel"),(IMP)accessibilityLabel,"@@:");
  objc_registerClassPair(overlayClass);
}

// The status window of a ControlCenter item, and Apple's SwiftUI view in it.
id statusWindow(const char *autosave) {
  id windows = msg(msg(cls("NSApplication"), "sharedApplication"), "windows");
  for (unsigned long i = 0, n = msg<unsigned long>(windows, "count"); i < n; i++) {
    id w = msg(windows, "objectAtIndex:", i);
    if (strcmp(object_getClassName(w), "NSStatusBarWindow")) continue;
    id item = msg(w, "statusItem");
    if (item && text(msg(item, "autosaveName")) == autosave) return w;
  }
  return nil;
}
id hostingView(id view, int depth = 0) {
  if (strstr(object_getClassName(view), "NSHostingView")) return view;
  if (depth > 3) return nil;
  id subviews = msg(view, "subviews");
  for (unsigned long i = 0, n = msg<unsigned long>(subviews, "count"); i < n; i++)
    if (id found = hostingView(msg(subviews, "objectAtIndex:", i), depth + 1)) return found;
  return nil;
}
// A replacement surface (status.mm) clears the native window's content view to an empty
// placeholder and moves the intact tree into its own panel. The host is then found from the
// status item's own view, which moved with the tree, instead of the window.
id hostedHost(id item) {
  if (!item) return nil;
  id view = msg(item, "view");
  if (!view) view = msg(item, "button");
  if (view) if (id host = hostingView(view)) return host;
  for (id node = view; node; node = msg(node, "superview"))
    if (!strcmp(object_getClassName(node), "NSStatusBarContentView")) return hostingView(node);
  return nil;
}
bool attached(const Item &item) {
  id window=item.host ? msg(item.host,"window") : nil;
  id identifier=window && window!=item.window ? msg(window,"identifier") : nil;
  // A replacement surface moves the intact host/overlay tree. Keep its original
  // status owner, and do not detach the overlay merely because its window changed.
  bool owned=window && item.window && (window==item.window ||
      (identifier && CFEqual((CFTypeRef)identifier,CFSTR("mak4.status-preview"))));
  if(!window && item.window && item.overlay && objc_getAssociatedObject(item.overlay,sel_registerName("mak4WindowlessTray")))owned=true;
  return item.overlay && item.nativeView && owned && msg(msg(item.window,"statusItem"),"view")==item.overlay;
}

// --- state tracking -------------------------------------------------------------
void show(Kind k, const std::string &icon, const std::string &label = {});
void track(Kind k, bool start);

// Sound: the default output device's volume and mute (CoreAudio listeners). A
// notification only names the property that changed; reading it is a blocking round
// trip to coreaudiod, which is busy applying that very change. So the listeners and
// reads run on a private serial queue (as ControlCenter's own Sound module does), read
// only the property that changed, and reach the main thread only when the icon's level
// changes. plasma-pa's thresholds: muted or 0, up to 25%, up to 75%, the rest.
dispatch_queue_t soundQueue = nullptr;
AudioObjectID outputDevice = kAudioObjectUnknown; // soundQueue state from here on
AudioObjectPropertyAddress volumeAddress{};
bool volumeKnown = false, muteKnown = false;
Float32 volume = 1;
UInt32 muted = 0;
const char *soundShown = nullptr;
const AudioObjectPropertyAddress defaultOutput{kAudioHardwarePropertyDefaultOutputDevice, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
const AudioObjectPropertyAddress muteAddress{kAudioDevicePropertyMute, kAudioDevicePropertyScopeOutput, kAudioObjectPropertyElementMain};
void readSound(bool readVolume, bool readMute) {
  UInt32 size = sizeof volume;
  if (readVolume && volumeKnown) AudioObjectGetPropertyData(outputDevice, &volumeAddress, 0, nullptr, &size, &volume);
  size = sizeof muted;
  if (readMute && muteKnown) AudioObjectGetPropertyData(outputDevice, &muteAddress, 0, nullptr, &size, &muted);
  int percent = int(std::lround(volume * 100));
  const char *icon = muted || percent == 0 ? "audio-volume-muted" : percent <= 25 ? "audio-volume-low"
                     : percent <= 75 ? "audio-volume-medium" : "audio-volume-high";
  if (icon == soundShown) return;
  soundShown = icon;
  dispatch_async(dispatch_get_main_queue(), ^{ if (items[Sound].on) show(Sound, icon); });
}
AudioObjectPropertyListenerBlock soundChanged() {
  static AudioObjectPropertyListenerBlock block = ^(UInt32 count, const AudioObjectPropertyAddress *changed) {
    bool mute = false, other = false;
    for (UInt32 i = 0; i < count; i++) (changed[i].mSelector == kAudioDevicePropertyMute ? mute : other) = true;
    readSound(other, mute);
  };
  return block;
}
void bindOutput(bool bind) {
  if (outputDevice != kAudioObjectUnknown) {
    if (volumeKnown) AudioObjectRemovePropertyListenerBlock(outputDevice, &volumeAddress, soundQueue, soundChanged());
    if (muteKnown) AudioObjectRemovePropertyListenerBlock(outputDevice, &muteAddress, soundQueue, soundChanged());
    outputDevice = kAudioObjectUnknown; volumeKnown = muteKnown = false;
  }
  volume = 1; muted = 0; soundShown = nullptr;
  if (!bind) return;
  UInt32 size = sizeof outputDevice;
  if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &defaultOutput, 0, nullptr, &size, &outputDevice) || !outputDevice) {
    outputDevice = kAudioObjectUnknown; return;
  }
  // The device's own main volume (one read) when it has one; the virtual main volume
  // ('vmvc', which CoreAudio emulates from the channels, ~5x the cost) otherwise.
  for (auto address : {AudioObjectPropertyAddress{kAudioDevicePropertyVolumeScalar, kAudioDevicePropertyScopeOutput, kAudioObjectPropertyElementMain},
                       AudioObjectPropertyAddress{'vmvc', kAudioDevicePropertyScopeOutput, kAudioObjectPropertyElementMain},
                       AudioObjectPropertyAddress{kAudioDevicePropertyVolumeScalar, kAudioDevicePropertyScopeOutput, 1}})
    if (AudioObjectHasProperty(outputDevice, &address)) { volumeAddress = address; volumeKnown = true; break; }
  muteKnown = AudioObjectHasProperty(outputDevice, &muteAddress);
  if (volumeKnown) AudioObjectAddPropertyListenerBlock(outputDevice, &volumeAddress, soundQueue, soundChanged());
  if (muteKnown) AudioObjectAddPropertyListenerBlock(outputDevice, &muteAddress, soundQueue, soundChanged());
}
AudioObjectPropertyListenerBlock outputChanged() {
  static AudioObjectPropertyListenerBlock block = ^(UInt32, const AudioObjectPropertyAddress *) { bindOutput(true); readSound(true, true); };
  return block;
}
void trackSound(bool start) {
  if (!soundQueue) soundQueue = dispatch_queue_create("org.mak4.menubar-icons.sound", DISPATCH_QUEUE_SERIAL);
  dispatch_sync(soundQueue, ^{
    if (start) {
      AudioObjectAddPropertyListenerBlock(kAudioObjectSystemObject, &defaultOutput, soundQueue, outputChanged());
      bindOutput(true); readSound(true, true);
    } else {
      AudioObjectRemovePropertyListenerBlock(kAudioObjectSystemObject, &defaultOutput, soundQueue, outputChanged());
      bindOutput(false);
    }
  });
}

// Battery: notify(3) posts only when the percentage, the power source or the
// battery set changes; one change often posts several, read once together. The
// icon names are Plasma's (battery-icon.c).
std::vector<int> batteryTokens;
bool batteryQueued = false; // main thread only
bool batteryPercentShown() {
  CFPreferencesAppSynchronize(CFSTR("com.apple.controlcenter"));
  auto value = CFPreferencesCopyValue(CFSTR("BatteryShowPercentage"), CFSTR("com.apple.controlcenter"),
                                      kCFPreferencesCurrentUser, kCFPreferencesCurrentHost);
  bool shown = value && CFGetTypeID(value) == CFBooleanGetTypeID() && CFBooleanGetValue((CFBooleanRef)value);
  if (value && CFGetTypeID(value) == CFNumberGetTypeID()) { int n = 0; CFNumberGetValue((CFNumberRef)value, kCFNumberIntType, &n); shown = n; }
  if (value) CFRelease(value);
  return shown;
}
void updateBattery() {
  std::string icon = "battery-missing", label;
  auto info = IOPSCopyPowerSourcesInfo();
  auto list = info ? IOPSCopyPowerSourcesList(info) : nullptr;
  for (CFIndex i = 0, n = list ? CFArrayGetCount(list) : 0; i < n; i++) {
    auto source = IOPSGetPowerSourceDescription(info, CFArrayGetValueAtIndex(list, i));
    if (!source || !CFEqual(CFDictionaryGetValue(source, CFSTR(kIOPSTypeKey)) ?: CFSTR(""), CFSTR(kIOPSInternalBatteryType))) continue;
    int current = 0, max = 100;
    if (auto v = (CFNumberRef)CFDictionaryGetValue(source, CFSTR(kIOPSCurrentCapacityKey))) CFNumberGetValue(v, kCFNumberIntType, &current);
    if (auto v = (CFNumberRef)CFDictionaryGetValue(source, CFSTR(kIOPSMaxCapacityKey))) CFNumberGetValue(v, kCFNumberIntType, &max);
    auto state = (CFStringRef)CFDictionaryGetValue(source, CFSTR(kIOPSPowerSourceStateKey));
    bool plugged = state && CFEqual(state, CFSTR(kIOPSACPowerValue));
    int percent = max > 0 ? int(std::lround(current * 100.0 / max)) : 0;
    char name[32];
    battery_icon(1, percent, plugged, name, sizeof name);
    icon = name;
    if (batteryPercentShown()) label = std::to_string(percent) + "%";
    break;
  }
  if (list) CFRelease(list);
  if (info) CFRelease(info);
  show(Battery, icon, label);
}
void trackBattery(bool start) {
  for (int token : batteryTokens) notify_cancel(token);
  batteryTokens.clear();
  if (!start) return;
  // powerd's percentage key (IOKit's private kIOPSNotifyPercentChange), then the public ones.
  for (auto name : {"com.apple.system.powersources.percent", kIOPSNotifyPowerSource, kIOPSNotifyAttach}) {
    int token;
    if (notify_register_dispatch(name, &token, dispatch_get_main_queue(), ^(int) {
          if (batteryQueued) return;
          batteryQueued = true;
          dispatch_async(dispatch_get_main_queue(), ^{ batteryQueued = false; if (!batteryTokens.empty()) updateBattery(); });
        }) == NOTIFY_STATUS_OK)
      batteryTokens.push_back(token);
  }
  updateBattery();
}

// Wi-Fi: mak4's own CoreWLAN client (ControlCenter's shared one keeps its delegate).
// plasma-nm's quarters (wifi::level); -disconnected when not joined, -off when the
// radio is off. Each monitoring session has its own delegate, which carries the
// session number, so CoreWLAN callbacks still in flight from a stopped client are
// recognised and dropped.
id wifiClient = nil, wifiDelegateObject = nil;
Class wifiDelegate = nil;
Ivar wifiSessionIvar = nullptr;
wifi::Channel wifiChannel;
std::string wifiUnmonitored; // event types CoreWLAN refused to monitor, for list
std::atomic<unsigned long> wifiQualityReports{0};
std::atomic<long> wifiLastQualityRSSI{0};
long wifiReadRSSI=0;
uint32_t sessionOf(id delegate) { return *(uint32_t *)((char *)delegate + ivar_getOffset(wifiSessionIvar)); }
bool currentSession(uint32_t session) { return wifiClient && session == wifiChannel.session(); }
void showWifi(int level) {
  show(Wifi, level == -2 ? "network-wireless-off" : level < 0 ? "network-wireless-disconnected"
             : "network-wireless-connected-" + std::string(level ? "" : "0") + std::to_string(level));
}
// A fresh read of the default interface: it supersedes any signal report waiting.
void updateWifi() {
  if (!wifiClient) return;
  id interface = msg(wifiClient, "interface");
  id name = interface ? msg(interface, "interfaceName") : nil;
  bool powered=interface && msg<bool>(interface, "powerOn");
  wifiReadRSSI=interface ? msg<long>(interface, "rssiValue") : 0;
  wifiChannel.follow(powered && wifiReadRSSI<0 && name ? msg<const char *>(name, "UTF8String") : "");
  showWifi(powered ? wifi::level(wifiReadRSSI) : -2);
}
// CoreWLAN calls these on its own queue. A burst of signal reports between two
// main-queue turns reaches the main thread as its last one; show() then skips a
// quarter that is already shown.
void wifiQuality(id self, SEL, id name, long rssi, double) {
  if(sessionOf(self)==wifiChannel.session()){
    wifiLastQualityRSSI=rssi;
    ++wifiQualityReports;
  }
  if (wifiChannel.post(sessionOf(self), name ? msg<const char *>(name, "UTF8String") : nullptr, wifi::level(rssi)))
    dispatch_async(dispatch_get_main_queue(), ^{
      if (auto level = wifiChannel.take(); level && wifiClient && items[Wifi].on) showWifi(*level);
    });
}
// Power, link, SSID and mode events, and ControlCenter's own (below), all ask for the same
// fresh read: a burst from any mix of them is one updateWifi() on the main thread.
std::atomic<uint32_t> wifiReadQueued{0}; // the session whose read is on the main queue
void queueWifiRead(uint32_t session) {
  if (!session || (session & 1) || session != wifiChannel.session()) return;
  // A callback paused before restart must not replace a newer queued session.
  uint32_t queued=wifiReadQueued;
  do { if(queued==session || queued>session)return; }
  while(!wifiReadQueued.compare_exchange_weak(queued,session));
  dispatch_async(dispatch_get_main_queue(), ^{
    uint32_t queued = session;
    wifiReadQueued.compare_exchange_strong(queued, 0); // before reading: a later event queues its own
    if (currentSession(session)) updateWifi();
  });
}
void wifiChanged(id self, SEL, id) { queueWifiRead(sessionOf(self)); }
void wifiInterrupted(id self, SEL) {
  uint32_t session = sessionOf(self);
  dispatch_async(dispatch_get_main_queue(), ^{
    if (currentSession(session) && items[Wifi].on) { track(Wifi, false); track(Wifi, true); }
  });
}
// ControlCenter's own Wi-Fi client delegate also hears the system's Wi-Fi changes:
// its UI state (two unsigned machine integers) and finished scans. While Wi-Fi is
// tracked, those two callbacks are wrapped: Apple's implementation runs first,
// unchanged, then one fresh updateWifi() read is queued on the main thread for each
// batch. Nothing is polled, scanned or replaced; mak4's own CoreWLAN client above
// stays as the fallback. A wrapper is installed only over a method the class itself
// implements with exactly the expected encoding; anything else is skipped and
// reported in list. If another hook has wrapped one since, it stays in that chain,
// still forwarding, idle until the next session, and is never wrapped twice.
const char *wifiNativeClass = "_TtC16ControlCenterAppP33_490C1B51F7237E5198021197DAA6045C18WiFiClientDelegate";
static_assert(sizeof(unsigned long) == 8, "Q is a 64-bit unsigned integer");
void wifiNativeUIState(id self, SEL cmd, unsigned long state, unsigned long previous);
void wifiNativeScan(id self, SEL cmd, id results);
struct NativeHook {
  const char *selector, *types;
  IMP hook;
  Method method = nullptr;           // where the hook is installed (or still in another hook's chain)
  std::atomic<IMP> original{nullptr}; // Apple's implementation; kept for callbacks in flight
};
NativeHook wifiNativeHooks[] = {{"didUpdateUIState:previous:", "v32@0:8Q16Q24", (IMP)wifiNativeUIState},
                                {"didFindScanResults:", "v24@0:8@16", (IMP)wifiNativeScan}};
std::atomic<uint32_t> wifiNativeSession{0}; // the Wi-Fi session hooked; 0 when idle
std::atomic<unsigned long> wifiNativeReports{0};
std::string wifiNative; // the hooks' state, for list
void wifiNativeEvent(uint32_t session) {
  if (!session || session != wifiNativeSession) return;
  ++wifiNativeReports;
  queueWifiRead(session);
}
void wifiNativeUIState(id self, SEL cmd, unsigned long state, unsigned long previous) {
  uint32_t session = wifiNativeSession;
  ((void (*)(id, SEL, unsigned long, unsigned long))wifiNativeHooks[0].original.load())(self, cmd, state, previous);
  wifiNativeEvent(session);
}
void wifiNativeScan(id self, SEL cmd, id results) {
  uint32_t session = wifiNativeSession;
  ((void (*)(id, SEL, id))wifiNativeHooks[1].original.load())(self, cmd, results);
  wifiNativeEvent(session);
}
Method ownMethod(Class c, SEL sel) { // not one inherited from a superclass
  unsigned count = 0;
  Method *methods = class_copyMethodList(c, &count), found = nullptr;
  for (unsigned i = 0; i < count && !found; i++) if (method_getName(methods[i]) == sel) found = methods[i];
  free(methods);
  return found;
}
void unhookWifiNative() {
  wifiNativeSession = 0;
  for (auto &h : wifiNativeHooks)
    if (h.method && method_getImplementation(h.method) == h.hook) {
      method_setImplementation(h.method, h.original);
      h.method = nullptr;
    }
}
void hookWifiNative(const char *className, uint32_t session) {
  unhookWifiNative();
  wifiNative.clear();
  Class c = objc_lookUpClass(className);
  if (!c) { wifiNative = "skipped: ControlCenter's Wi-Fi delegate class not found"; return; }
  std::string hooked, skipped;
  auto note = [](std::string &list, const std::string &what) { list += (list.empty() ? "" : ", ") + what; };
  Method methods[std::size(wifiNativeHooks)] = {};
  for (size_t i = 0; i < std::size(wifiNativeHooks); i++) { // validate everything before changing anything
    auto &h = wifiNativeHooks[i];
    Method m = ownMethod(c, sel_registerName(h.selector));
    const char *types = m ? method_getTypeEncoding(m) : nullptr;
    if (!m) note(skipped, std::string(h.selector) + " not implemented");
    else if (!types || strcmp(types, h.types)) note(skipped, std::string(h.selector) + " is " + (types ? types : "untyped"));
    else if (h.method && h.method != m) note(skipped, std::string(h.selector) + " still wrapped elsewhere");
    else methods[i] = m;
  }
  wifiNativeSession = session;
  for (size_t i = 0; i < std::size(wifiNativeHooks); i++) {
    auto &h = wifiNativeHooks[i];
    if (!methods[i]) continue;
    note(hooked, h.selector);
    // Still in another hook's chain: forwarding again from now on (unless that hook
    // has since put Apple's implementation back, which drops this one).
    if (h.method && method_getImplementation(methods[i]) != h.original) continue;
    h.original = method_getImplementation(methods[i]);
    if (IMP before = method_setImplementation(methods[i], h.hook); before != h.original) h.original = before;
    h.method = methods[i];
  }
  if (!hooked.empty()) wifiNative = "hooked " + hooked;
  if (!skipped.empty()) wifiNative += (wifiNative.empty() ? "" : "; ") + std::string("skipped ") + skipped;
}
void trackWifi(bool start) {
  unhookWifiNative();
  wifiNative.clear();
  wifiNativeReports = 0;
  wifiChannel.stop();
  if (wifiClient) {
    msg<bool>(wifiClient, "stopMonitoringAllEventsAndReturnError:", (id *)nullptr);
    msg<void>(wifiClient, "setDelegate:", nil);
    msg<void>(wifiClient, "release");
    wifiClient = nil;
  }
  // CoreWLAN holds its delegate weakly, so a callback in flight keeps this one alive.
  if (wifiDelegateObject) { msg<void>(wifiDelegateObject, "release"); wifiDelegateObject = nil; }
  wifiUnmonitored.clear();
  wifiQualityReports=0;wifiLastQualityRSSI=0;wifiReadRSSI=0;
  if (!start) return;
  dlopen("/System/Library/Frameworks/CoreWLAN.framework/CoreWLAN", RTLD_NOW);
  need(objc_getClass("CWWiFiClient"), "CoreWLAN is not available");
  if (!wifiDelegate) {
    char name[64];
    snprintf(name, sizeof name, "MAK4WiFiEvents_%lx", (unsigned long)(uintptr_t)&trackWifi);
    wifiDelegate = objc_allocateClassPair(objc_getClass("NSObject"), name, 0);
    class_addIvar(wifiDelegate, "session", sizeof(uint32_t), 2, "I");
    class_addMethod(wifiDelegate, sel_registerName("linkQualityDidChangeForWiFiInterfaceWithName:rssi:transmitRate:"), (IMP)wifiQuality, "v@:@qd");
    for (auto s : {"powerStateDidChangeForWiFiInterfaceWithName:", "linkDidChangeForWiFiInterfaceWithName:", "ssidDidChangeForWiFiInterfaceWithName:", "modeDidChangeForWiFiInterfaceWithName:"})
      class_addMethod(wifiDelegate, sel_registerName(s), (IMP)wifiChanged, "v@:@");
    class_addMethod(wifiDelegate, sel_registerName("clientConnectionInterrupted"), (IMP)wifiInterrupted, "v@:");
    if (auto protocol = objc_getProtocol("CWEventDelegate")) class_addProtocol(wifiDelegate, protocol);
    objc_registerClassPair(wifiDelegate);
    wifiSessionIvar = class_getInstanceVariable(wifiDelegate, "session");
  }
  wifiDelegateObject = msg(msg((id)wifiDelegate, "alloc"), "init");
  *(uint32_t *)((char *)wifiDelegateObject + ivar_getOffset(wifiSessionIvar)) = wifiChannel.start();
  wifiClient = msg(msg(cls("CWWiFiClient"), "alloc"), "init");
  msg<void>(wifiClient, "setDelegate:", wifiDelegateObject);
  // CWEventType: 1 power, 2 SSID, 5 link, 6 link quality, 7 mode
  for (auto [type, what] : {std::pair{1L, "power"}, {2L, "SSID"}, {5L, "link"}, {6L, "link quality"}, {7L, "mode"}}) {
    id error = nil;
    if (!msg<bool>(wifiClient, "startMonitoringEventWithType:error:", type, &error))
      wifiUnmonitored += (wifiUnmonitored.empty() ? "" : ", ") + std::string(what) +
                         (error ? " (error " + std::to_string(msg<long>(error, "code")) + ")" : "");
  }
  hookWifiNative(wifiNativeClass, wifiChannel.session()); // before the read: no event falls between
  updateWifi();
}

// Bluetooth (bluedevil): off, on, or -activated with a device connected. IOBluetooth
// posts power notifications and calls back on each device connection.
std::vector<id> bluetoothObservers, bluetoothNotes; // NSNotification observers, IOBluetoothUserNotifications
Class bluetoothClass = nil;
id bluetoothTarget = nil;
void updateBluetooth() {
  id controller = msg(cls("IOBluetoothHostController"), "defaultController");
  bool on = controller && msg<int>(controller, "powerState") == 1, connected = false; // kBluetoothHCIPowerStateON
  id devices = on ? msg(cls("IOBluetoothDevice"), "pairedDevices") : nil;
  for (unsigned long i = 0, n = devices ? msg<unsigned long>(devices, "count") : 0; i < n && !connected; i++)
    connected = msg<bool>(msg(devices, "objectAtIndex:", i), "isConnected");
  show(Bluetooth, !on ? "network-bluetooth-inactive" : connected ? "network-bluetooth-activated" : "network-bluetooth");
}
void bluetoothDisconnected(id, SEL, id note, id) {
  msg<void>(note, "unregister");
  auto it = std::find(bluetoothNotes.begin(), bluetoothNotes.end(), note);
  if (it != bluetoothNotes.end()) { msg<void>(note, "release"); bluetoothNotes.erase(it); }
  updateBluetooth();
}
void bluetoothConnected(id self, SEL, id, id device) {
  if (id note = msg(device, "registerForDisconnectNotification:selector:", self, sel_registerName("disconnected:device:")))
    bluetoothNotes.push_back(msg(note, "retain"));
  updateBluetooth();
}
void trackBluetooth(bool start) {
  id center = msg(cls("NSNotificationCenter"), "defaultCenter");
  for (id observer : bluetoothObservers) { msg<void>(center, "removeObserver:", observer); msg<void>(observer, "release"); }
  for (id note : bluetoothNotes) { msg<void>(note, "unregister"); msg<void>(note, "release"); }
  bluetoothObservers.clear(); bluetoothNotes.clear();
  if (!start) return;
  void *framework = dlopen("/System/Library/Frameworks/IOBluetooth.framework/IOBluetooth", RTLD_NOW);
  need(framework && objc_getClass("IOBluetoothHostController"), "IOBluetooth is not available");
  id queue = msg(cls("NSOperationQueue"), "mainQueue");
  void (^changed)(id) = ^(id) { updateBluetooth(); };
  for (auto symbol : {"IOBluetoothHostControllerPoweredOnNotification", "IOBluetoothHostControllerPoweredOffNotification"})
    if (auto name = (id *)dlsym(framework, symbol))
      bluetoothObservers.push_back(msg(msg(center, "addObserverForName:object:queue:usingBlock:", *name, nil, queue, changed), "retain"));
  if (!bluetoothClass) {
    char name[64];
    snprintf(name, sizeof name, "MAK4BluetoothEvents_%lx", (unsigned long)(uintptr_t)&trackBluetooth);
    bluetoothClass = objc_allocateClassPair(objc_getClass("NSObject"), name, 0);
    class_addMethod(bluetoothClass, sel_registerName("connected:device:"), (IMP)bluetoothConnected, "v@:@@");
    class_addMethod(bluetoothClass, sel_registerName("disconnected:device:"), (IMP)bluetoothDisconnected, "v@:@@");
    objc_registerClassPair(bluetoothClass);
    bluetoothTarget = msg(msg((id)bluetoothClass, "alloc"), "init");
  }
  // Called at once for devices already connected, then for each new connection.
  if (id note = msg(cls("IOBluetoothDevice"), "registerForConnectNotifications:selector:", bluetoothTarget, sel_registerName("connected:device:")))
    bluetoothNotes.push_back(msg(note, "retain"));
  updateBluetooth();
}

// Now playing (shown while an app plays media): MediaRemote's playing state.
// ControlCenter registers for these notifications itself; registering again is
// harmless, and mak4 never unregisters, which would switch off ControlCenter's own.
id playingObserver = nil;
void updatePlaying() {
  using Get = void (*)(dispatch_queue_t, void (^)(Boolean));
  static auto get = (Get)dlsym(RTLD_DEFAULT, "MRMediaRemoteGetNowPlayingApplicationIsPlaying");
  if (!get) return show(NowPlaying, "media-playback-playing");
  get(dispatch_get_main_queue(), ^(Boolean playing) {
    if (items[NowPlaying].on) show(NowPlaying, playing ? "media-playback-playing" : "media-playback-paused");
  });
}
void trackPlaying(bool start) {
  id center = msg(cls("NSNotificationCenter"), "defaultCenter");
  if (playingObserver) { msg<void>(center, "removeObserver:", playingObserver); msg<void>(playingObserver, "release"); playingObserver = nil; }
  if (!start) return;
  void *framework = dlopen("/System/Library/PrivateFrameworks/MediaRemote.framework/MediaRemote", RTLD_NOW);
  static bool registered = false;
  if (auto reg = (void (*)(dispatch_queue_t))(framework ? dlsym(framework, "MRMediaRemoteRegisterForNowPlayingNotifications") : nullptr); reg && !registered) {
    reg(dispatch_get_main_queue()); registered = true;
  }
  if (auto name = framework ? (id *)dlsym(framework, "kMRMediaRemoteNowPlayingApplicationIsPlayingDidChangeNotification") : nullptr) {
    void (^changed)(id) = ^(id) { updatePlaying(); };
    playingObserver = msg(msg(center, "addObserverForName:object:queue:usingBlock:", *name, nil, msg(cls("NSOperationQueue"), "mainQueue"), changed), "retain");
  }
  updatePlaying();
}

void track(Kind k, bool start) {
  switch (k) {
  case Sound: trackSound(start); break;
  case Wifi: trackWifi(start); break;
  case Bluetooth: trackBluetooth(start); break;
  case Battery: trackBattery(start); break;
  case NowPlaying: trackPlaying(start); break;
  case ControlCenter: if (start) show(ControlCenter, "arrow-down"); break; // ExpanderArrow.qml, TopEdge
  case Clock: trackClock(start); break;
  default: break;
  }
}

// --- attaching to ControlCenter's items ------------------------------------------
void show(Kind k, const std::string &icon, const std::string &label) {
  auto &item = items[k];
  if (item.icon == icon && item.label == label) return; // the common case: nothing changed
  item.icon = icon; item.label = label; counts.shown++;
  if (item.overlay) msg<void>(item.overlay, "setNeedsDisplay:", true);
}
void detach(Kind k) {
  auto &item = items[k];
  if(item.nativeView){
    id nativeItem=msg(item.window,"statusItem");
    if(nativeItem && msg(nativeItem,"view")==item.overlay){
      msg<void>(nativeItem,"_setInternalItemPadding:",item.nativePadding);
      msg<void>(nativeItem,"setView:",item.nativeView);
    }
    msg<void>(item.nativeView,"release");item.nativeView=nil;
  }
  if (item.overlay) {
    if(item.tracking){msg<void>(item.trackingView,"removeTrackingArea:",item.tracking);msg<void>(item.tracking,"release");item.tracking=nil;}
    if(item.trackingView){msg<void>(item.trackingView,"release");item.trackingView=nil;}
    item.hovered=false;
    msg<void>(item.overlay, "removeFromSuperview");
    msg<void>(item.overlay, "release");
  }
  if (item.host) msg<void>(item.host,"release");
  if (item.window) msg<void>(item.window, "release");
  track(k, false);
  releaseComposite(k);
  item.window = item.host = item.overlay = nil;
  item.icon.clear(); item.label.clear(); item.hovered = false;
}
bool attach(Kind k) {
  auto &item = items[k];
  if (attached(item)) return true;
  if (item.window || item.overlay) detach(k); // Apple rebuilt the item
  id window = statusWindow(autosaves[k]);
  id host = window ? hostingView(msg(window, "contentView")) : nil;
  if (!host && window) host = hostedHost(msg(window, "statusItem")); // moved by a replacement surface
  if (!host) return false; // not in the menu bar now; attached when it appears
  id nativeItem=msg(window,"statusItem");
  if(!nativeItem || (k!=Clock && !activation.ready(nativeItem)))return false;
  Method padding=class_getInstanceMethod(object_getClass(nativeItem),sel_registerName("_setInternalItemPadding:"));
  Method paddingGetter=class_getInstanceMethod(object_getClass(nativeItem),sel_registerName("_internalItemPadding"));
  if(!padding || strcmp(method_getTypeEncoding(padding),"v24@0:8d16") || !paddingGetter || strcmp(method_getTypeEncoding(paddingGetter),"d16@0:8"))return false;
  makeClasses();
  item.window = msg(window,"retain");item.nativeView=msg(msg(nativeItem,"view"),"retain");
  item.nativePadding=msg<double>(nativeItem,"_internalItemPadding");
  item.overlay = msg(msg((id)overlayClass, "alloc"), "initWithFrame:", CGRectMake(0,0,k==Clock?msg<CGRect>(host,"frame").size.width:22,22));
  item.host=msg(item.overlay,"retain");
  msg<void>(item.overlay, "setWantsLayer:", true);
  msg<void>(item.overlay, "setLayerContentsRedrawPolicy:", 2L); // NSViewLayerContentsRedrawDuringViewResize
  msg<void>(item.overlay, "setAutoresizingMask:", 18UL);        // width and height follow Apple's view
  // Replace the native renderer in the item's actual content ownership path.
  // The original view is detached, retained only for exact off restoration.
  msg<void>(nativeItem,"setView:",item.overlay);
  msg<void>(nativeItem,"_setInternalItemPadding:",4.);
  // AppKit only asks for tracking areas on later geometry changes; hover must work at once.
  msg<void>(item.overlay, "updateTrackingAreas");
  track(k, true); // sets the icon
  msg<void>(item.overlay, "setNeedsDisplay:", true);
  return true;
}
// Status items come and go (Bluetooth or Sound shown only when in use, settings
// changes, a rebuilt item). Status windows report occlusion changes when they are
// ordered in or out, so that is when wanted items are (re)attached.
id windowObserver = nil;
void reattach() {
  for (int k = 0; k < KindCount; k++)
    if (items[k].on && autosaves[k] && !attached(items[k])) try { attach(Kind(k)); } catch (...) {}
}
void observeWindows(bool start) {
  id center = msg(cls("NSNotificationCenter"), "defaultCenter");
  if(expanderObserver && !start){msg<void>(center,"removeObserver:",expanderObserver);msg<void>(expanderObserver,"release");expanderObserver=nil;}
  if(!start){if(expanderWindow)msg<void>(expanderWindow,"release");expanderWindow=nil;expanderState(false);}
  if (windowObserver && !start) { msg<void>(center, "removeObserver:", windowObserver); msg<void>(windowObserver, "release"); windowObserver = nil; }
  if (!start || windowObserver) return;
  void (^changed)(id) = ^(id note) {
    if (!strcmp(object_getClassName(msg(note, "object")), "NSStatusBarWindow")) reattach();
    if(msg(note,"object")==expanderWindow)expanderState(msg<bool>(expanderWindow,"isVisible"));
  };
  windowObserver = msg(msg(center, "addObserverForName:object:queue:usingBlock:", str("NSWindowDidChangeOcclusionStateNotification"),
                           nil, msg(cls("NSOperationQueue"), "mainQueue"), changed), "retain");
  void (^popup)(id)=^(id note){
    if(expanderWindow)msg<void>(expanderWindow,"release");
    bool expander=msg<bool>(msg(msg(note,"userInfo"),"objectForKey:",str("expander")),"boolValue");
    expanderWindow=expander?msg(msg(note,"object"),"retain"):nil;
    expanderState(expanderWindow && msg<bool>(expanderWindow,"isVisible"));
  };
  expanderObserver=msg(msg(center,"addObserverForName:object:queue:usingBlock:",str("org.mak4.tray.popup-window"),nil,msg(cls("NSOperationQueue"),"mainQueue"),popup),"retain");
}

// --- TextInputMenuAgent: the keyboard item ----------------------------------------
// TextInputMenuAgent asks -[TIMPrivate titleImage] (behind AppleTextInputMenu) for
// the status item's image whenever the input source changes; Apple's renders a new
// image on every call. The replacement answers with the source's short name as text
// (Plasma's keyboard-layout label), or Oxygen's keyboard for a source without a
// language: one cached image per source.
Method titleImageMethod = nullptr, alternateImageMethod = nullptr;
IMP realTitleImage = nullptr, realAlternateImage = nullptr;
id keyboardImage = nil;
std::string keyboardSource;
std::string currentSource(std::string &label) {
  std::string sourceId;
  if (auto source = TISCopyCurrentKeyboardInputSource()) {
    if (auto value = TISGetInputSourceProperty(source, kTISPropertyInputSourceID)) sourceId = text((id)value);
    auto languages = (CFArrayRef)TISGetInputSourceProperty(source, kTISPropertyInputSourceLanguages);
    if (languages && CFArrayGetCount(languages)) label = text((id)CFArrayGetValueAtIndex(languages, 0));
    CFRelease(source);
  }
  label = label.substr(0, label.find('-'));
  return sourceId;
}
id titleImage(id self, SEL cmd) {
  if (!items[Keyboard].on) return ((id (*)(id, SEL))realTitleImage)(self, cmd);
  counts.skipped++;
  std::string label, source = currentSource(label);
  if (keyboardImage && source == keyboardSource) return keyboardImage;
  counts.shown++;
  CGImageRef icon = label.empty() ? iconImage("input-keyboard", true) : nullptr;
  double width = 22;
  if (!label.empty()) { // measure the label as drawGroup lays it out
    auto font = CTFontCreateUIFontForLanguage(kCTFontUIFontSystem, 13, nullptr);
    const void *keys[] = {kCTFontAttributeName}, *values[] = {font};
    auto attrs = CFDictionaryCreate(nullptr, keys, values, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    auto string = CFStringCreateWithCString(nullptr, label.c_str(), kCFStringEncodingUTF8);
    auto attributed = CFAttributedStringCreate(nullptr, string, attrs);
    auto line = CTLineCreateWithAttributedString(attributed);
    width = std::ceil(CTLineGetTypographicBounds(line, nullptr, nullptr, nullptr));
    CFRelease(line); CFRelease(attributed); CFRelease(string); CFRelease(attrs); CFRelease(font);
  }
  // Drawn when AppKit draws the button.
  BOOL (^draw)(CGRect) = ^BOOL(CGRect rect) {
    auto ctx = msg<CGContextRef>(msg(cls("NSGraphicsContext"), "currentContext"), "CGContext");
    drawGroup(ctx, rect.size.width, rect.size.height, icon, label);
    return YES;
  };
  if (keyboardImage) msg<void>(keyboardImage, "release");
  keyboardImage = msg(msg(cls("NSImage"), "imageWithSize:flipped:drawingHandler:", CGSizeMake(width, 22), false, draw), "retain");
  keyboardSource = source;
  return keyboardImage;
}
id alternateImage(id self, SEL cmd) {
  if (!items[Keyboard].on) return ((id (*)(id, SEL))realAlternateImage)(self, cmd);
  return titleImage(self, sel_registerName("titleImage"));
}
id inputMenu() {
  id delegate = msg(msg(cls("NSApplication"), "sharedApplication"), "delegate");
  return delegate && msg<bool>(delegate, "respondsToSelector:", sel_registerName("textInputMenu")) ? msg(delegate, "textInputMenu") : nil;
}
id inputButton() {
  id delegate = msg(msg(cls("NSApplication"), "sharedApplication"), "delegate");
  id item = delegate && msg<bool>(delegate, "respondsToSelector:", sel_registerName("statusItem")) ? msg(delegate, "statusItem") : nil;
  return item ? msg(item, "button") : nil;
}
// The agent's own refresh: it re-reads titleImage and sets it on the status item.
void refreshInputItem() {
  id menu = inputMenu();
  Ivar ivar = menu ? class_getInstanceVariable(object_getClass(menu), "_private") : nullptr;
  id priv = ivar ? object_getIvar(menu, ivar) : nil;
  if (priv && msg<bool>(priv, "respondsToSelector:", sel_registerName("sendIconChangedNotification")))
    msg<void>(priv, "sendIconChangedNotification");
}
void keyboard(bool on) {
  if (on && !realTitleImage) {
    Class menuClass = objc_getClass("TIMPrivate");
    titleImageMethod = class_getInstanceMethod(menuClass, sel_registerName("titleImage"));
    alternateImageMethod = class_getInstanceMethod(menuClass, sel_registerName("alternateTitleImage"));
    need(titleImageMethod && alternateImageMethod, "Unsupported TextInputMenuAgent: no TIMPrivate titleImage");
    realTitleImage = method_setImplementation(titleImageMethod, (IMP)titleImage);
    realAlternateImage = method_setImplementation(alternateImageMethod, (IMP)alternateImage);
  }
  items[Keyboard].on = on;
  if (!on && keyboardImage) { msg<void>(keyboardImage, "release"); keyboardImage = nil; keyboardSource.clear(); }
  refreshInputItem();
}
void unhookKeyboard() { // as unhookLayout: a hook something else wrapped keeps forwarding
  if (realTitleImage && method_getImplementation(titleImageMethod) == (IMP)titleImage) {
    method_setImplementation(titleImageMethod, realTitleImage); realTitleImage = nullptr;
  }
  if (realAlternateImage && method_getImplementation(alternateImageMethod) == (IMP)alternateImage) {
    method_setImplementation(alternateImageMethod, realAlternateImage); realAlternateImage = nullptr;
  }
}

// --- commands ------------------------------------------------------------------
bool serves(Kind k) { return k == Keyboard ? inputAgent : controlCenter; }
std::vector<Kind> selected(const std::vector<std::string> &args, size_t from) {
  std::vector<Kind> kinds;
  for (size_t i = from; i < args.size(); i++) {
    int k = 0;
    while (k < KindCount && args[i] != names[k]) k++;
    need(k < KindCount, "Unknown status icon: " + args[i]);
    if (serves(Kind(k))) kinds.push_back(Kind(k));
  }
  if (from >= args.size())
    for (int k = 0; k < KindCount; k++) if (serves(Kind(k))) kinds.push_back(Kind(k));
  return kinds;
}
void turn(Kind k, bool on) {
  if (k == Keyboard) { keyboard(on); return; }
  items[k].on = on;
  if (on) attach(k); else detach(k);
}
// "Oxygen sound wifi; Apple's bluetooth" for this process.
std::string summary() {
  std::string on, waiting, off;
  for (int k = 0; k < KindCount; k++) {
    if (!serves(Kind(k))) continue;
    auto &list = !items[k].on ? off : k == Keyboard || attached(items[k]) ? on : waiting;
    list += std::string(list.empty() ? "" : " ") + names[k];
  }
  std::string s;
  auto add = [&](const char *what, const std::string &list) { if (!list.empty()) s += (s.empty() ? "" : "; ") + std::string(what) + list; };
  add("Oxygen ", on); add("Oxygen once in the menu bar ", waiting); add("Apple's ", off);
  return s;
}
void releaseAll() {
  for (int k = 0; k < KindCount; k++) if (serves(Kind(k)) && items[k].on) turn(Kind(k), false);
  observeWindows(false);
  unhookKeyboard();
  clearIcons();
}
} // namespace

// args: set ASSETDIR [ICON...] | restore [ICON...] | verify [ICON...] | list
// Without ICONs, every icon this process shows. set and restore change only the named icons.
void runtime::handle(const std::vector<std::string> &args, std::ostringstream &out) {
  static bool roles = [] {
    std::string bundle = text(msg(msg(cls("NSBundle"), "mainBundle"), "bundleIdentifier"));
    controlCenter = bundle == "com.apple.controlcenter";
    inputAgent = bundle == "com.apple.TextInputMenuAgent";
    return true;
  }();
  (void)roles;
  need(controlCenter || inputAgent, "menubar-icons runs in ControlCenter and TextInputMenuAgent only");
  need(!args.empty(), "usage: set ASSETDIR [ICON...] | restore [ICON...] | verify [ICON...] | list");
  const auto &cmd = args[0];
  if (cmd == "set") {
    need(args.size() >= 2, "set needs the icon directory");
    auto kinds = selected(args, 2);
    // The copied artwork keeps its path across updates, so every set reloads it.
    // Composites and layer contents hold the old artwork until redrawn.
    clearIcons(); assets = args[1];
    for (int k = 0; k < KindCount; k++) {
      releaseComposite(Kind(k));
      if (items[k].overlay) msg<void>(items[k].overlay, "setNeedsDisplay:", true);
    }
    need(iconImage("arrow-down", true), "No Oxygen status icons in " + assets);
    if (controlCenter) observeWindows(true);
    for (auto k : kinds) turn(k, true);
    out << "PASS: status icons: " << summary() << ".\n";
  } else if (cmd == "restore") {
    for (auto k : selected(args, 1)) if (items[k].on) turn(k, false);
    bool any = false;
    for (int k = 0; k < KindCount; k++) any |= serves(Kind(k)) && items[k].on;
    if (!any) observeWindows(false);
    out << "PASS: status icons: " << summary() << ".\n";
  } else if (cmd == "list") { // what each icon shows now
    for (int k = 0; k < KindCount; k++) {
      if (!serves(Kind(k))) continue;
      out << names[k] << "\t";
      if (!items[k].on) out << "Apple's";
      else if (k == Keyboard) out << "label " << keyboardSource;
      else if (!attached(items[k])) out << "Oxygen once in the menu bar";
      else if (k == Clock) {
        id status = items[k].window ? msg(items[k].window, "statusItem") : nil;
        out << "KDE clock " << clockState.content.width << "x" << clockState.content.height << " (requested length " << clockLength
            << ", item length " << (status ? msg<double>(status, "length") : -1) << ", original " << originalClockLength
            << ", window width " << (items[k].window ? msg<CGRect>(items[k].window, "frame").size.width : -1)
            << ", host width " << (items[k].host ? msg<CGRect>(items[k].host, "frame").size.width : -1) << ")";
      }
      else out << items[k].icon << (items[k].label.empty() ? "" : " " + items[k].label);
      if (k == Wifi && items[k].on && !wifiUnmonitored.empty()) out << " (not monitored: " << wifiUnmonitored << ")";
      if (k == Wifi && items[k].on) {
        auto reports=wifiQualityReports.load();
        out << " (read RSSI " << wifiReadRSSI << " dBm; quality reports " << reports;
        if(reports)out << "; last report " << wifiLastQualityRSSI.load() << " dBm";
        out << ")";
        if (!wifiNative.empty()) out << " (native: " << wifiNative << "; events " << wifiNativeReports.load() << ")";
      }
      out << "\n";
    }
    out << "Input image replacements: " << counts.skipped << ", Oxygen icon changes: " << counts.shown << "\n";
  } else if (cmd == "verify") {
    auto kinds = selected(args, 1);
    bool any = false;
    for (auto k : kinds) {
      if (args.size() > 1) need(items[k].on, std::string(names[k]) + " is Apple's");
      if (!items[k].on) continue;
      any = true;
      if (k == Keyboard) {
        id button = inputButton();
        need(method_getImplementation(titleImageMethod) == (IMP)titleImage, "keyboard: the titleImage hook was replaced");
        need(!button || !keyboardImage || msg(button, "image") == keyboardImage, "keyboard: the status item shows another image");
      } else if (items[k].window) {
        need(attached(items[k]), std::string(names[k]) + ": Apple's icon is back; apply again");
      }
    }
    need(any, "No Oxygen status icons in this process");
    out << "PASS: status icons: " << summary() << ".";
    // Hover state and tracking, so input delivery can be checked without screenshots.
    for (auto k : kinds) if (items[k].on && items[k].overlay && k != Clock)
      out << " " << names[k] << "(hover=" << items[k].hovered << ",tracking=" << (items[k].tracking ? 1 : 0)
          << ",window=" << (msg(items[k].overlay, "window") ? 1 : 0)
          << ",shown=" << (k == ControlCenter || !items[k].label.empty() ? "composite"
               : msg(msg(items[k].overlay, "layer"), "contents") == (id)iconImage(items[k].icon, true, true) ? "active"
               : msg(msg(items[k].overlay, "layer"), "contents") == (id)iconImage(items[k].icon, true, false) ? "normal" : "other") << ")";
    out << "\n";
  } else
    throw std::runtime_error("Unknown command: " + cmd);
}
void runtime::release() { releaseAll(); }
