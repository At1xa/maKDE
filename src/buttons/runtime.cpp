// Oxygen window buttons in a live AppKit app: the close / minimize / zoom "traffic
// lights" show KDE Oxygen's buttons (assets/oxygen-buttons, see export.cpp).
// Loaded by the native app controller (controller.mm); nothing on disk changes.
//
// The standard buttons are _NSThemeWidget views whose _NSThemeWidgetCell sets the
// view's layer contents in updateLayerWithFrame:inView:. The hook sets the Oxygen
// image for the button's state instead. AppKit lights all three up together on
// hover; Oxygen highlights only the button under the pointer, so each button also
// gets a tracking area that redraws it on enter/exit.
#include "../dock/port.hpp"
#include <atomic>
#include <array>
#include <dispatch/dispatch.h>
#include <pthread.h>
#include <set>
#include <string>

namespace {
std::atomic<bool> enabled{false};
std::string assets;           // directory with NAME_STATE@{1,2}x.png
std::array<CGImageRef, 60> images{};
std::array<bool, 60> attempted{};
const char *kinds[] = {"close", "minimize", "maximize"};
const char *states[] = {"active", "inactive", "hover", "pressed", "disabled"};
Method updateMethod = nullptr;
IMP realUpdate = nullptr;
Class tracker = nil;          // owner of our tracking areas
const char hoverKey = 0, trackedKey = 0, drawnKey = 0, kindKey = 0;
bool installed = false;

void clearImages() {
  for (auto &img : images) { if (img) CGImageRelease(img); img = nullptr; }
  attempted.fill(false);
}
CGImageRef image(unsigned kind, unsigned state, bool dark, bool retina) {
  unsigned index = ((kind * 5 + state) * 2 + dark) * 2 + retina;
  auto &img = images[index];
  if (attempted[index]) return img;
  attempted[index] = true;
  char name[80];
  snprintf(name, sizeof name, "/%s_%s%s@%dx.png", kinds[kind], states[state], dark ? "_dark" : "", retina ? 2 : 1);
  try { img = loadImage(assets + name); } catch (...) {}
  return img;
}

void redraw(id button) {
  msg<void>(button, "setNeedsDisplay:", true);
  if (id layer = msg(button, "layer"))
    msg<void>(layer, "setNeedsDisplay");
}

// Tracking-area owner: remembers which button the pointer is in.
void entered(id, SEL, id event) {
  id button = msg(msg(msg(msg(event, "trackingArea"), "userInfo"), "objectForKey:", str("button")), "nonretainedObjectValue");
  objc_setAssociatedObject(button, &hoverKey, msg(cls("NSNumber"), "numberWithBool:", true), OBJC_ASSOCIATION_RETAIN_NONATOMIC);
  redraw(button);
}
void exited(id, SEL, id event) {
  id button = msg(msg(msg(msg(event, "trackingArea"), "userInfo"), "objectForKey:", str("button")), "nonretainedObjectValue");
  objc_setAssociatedObject(button, &hoverKey, nil, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
  redraw(button);
}

void track(id button) {
  if (objc_getAssociatedObject(button, &trackedKey))
    return;
  static id owner = msg(msg((id)tracker, "alloc"), "init");
  // NSTrackingMouseEnteredAndExited | NSTrackingActiveAlways | NSTrackingInVisibleRect
  unsigned long options = 0x01 | 0x80 | 0x200;
  id info = msg(cls("NSDictionary"), "dictionaryWithObject:forKey:", msg(cls("NSValue"), "valueWithNonretainedObject:", button), str("button"));
  id area = msg(msg(cls("NSTrackingArea"), "alloc"), "initWithRect:options:owner:userInfo:",
                CGRectZero, options, owner, info);
  msg<void>(button, "addTrackingArea:", area);
  objc_setAssociatedObject(button, &trackedKey, area, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
  msg<void>(area, "release");
}

// AppKit's own titlebar is a translucent, vibrant material, so the Oxygen puck for the
// system appearance does not read against it; such windows take the other colour set
// (light pucks in dark mode, dark pucks in light mode). Decided from the window, never
// from which app it is: a titled window shows AppKit's material unless it asks for a
// transparent titlebar. Then its content shows through, and only AppKit vibrancy there
// (an NSVisualEffectView under the buttons, like a sidebar) counts; an app drawing its
// own chrome (web views, GL, custom toolbars) keeps the scheme for the appearance.
bool vibrantBehind(id view, CGPoint point, unsigned depth) {
  static id effect = cls("NSVisualEffectView");
  if (!view || depth > 32 || msg<bool>(view, "isHidden")) return false;
  if (msg<bool>(view, "isKindOfClass:", effect)) return true;
  id subviews = msg(view, "subviews");
  for (unsigned long i = msg<unsigned long>(subviews, "count"); i-- > 0;) { // frontmost first
    id child = msg(subviews, "objectAtIndex:", i);
    CGPoint local = msg<CGPoint>(child, "convertPoint:fromView:", point, view);
    if (CGRectContainsPoint(msg<CGRect>(child, "bounds"), local)) return vibrantBehind(child, local, depth + 1);
  }
  return false;
}
bool reverseScheme(id window, id button) {
  static char key;
  if (id cached = objc_getAssociatedObject(window, &key)) return msg<bool>(cached, "boolValue");
  bool native = false;
  if (msg<unsigned long>(window, "styleMask") & 1) { // NSWindowStyleMaskTitled
    if (!msg<bool>(window, "titlebarAppearsTransparent")) native = true;
    else if (id content = msg(window, "contentView")) {
      CGRect frame = msg<CGRect>(button, "bounds");
      CGPoint centre = msg<CGPoint>(button, "convertPoint:toView:", CGPointMake(CGRectGetMidX(frame), CGRectGetMidY(frame)), nil);
      native = vibrantBehind(content, msg<CGPoint>(content, "convertPoint:fromView:", centre, nil), 0);
    }
  }
  // Content can appear after the first draw, so only a settled answer is kept.
  if (native || !msg<bool>(window, "titlebarAppearsTransparent"))
    objc_setAssociatedObject(window, &key, msg(cls("NSNumber"), "numberWithBool:", native), OBJC_ASSOCIATION_RETAIN_NONATOMIC);
  return native;
}
template <class R = id, class... A> R send(id object, SEL selector, A... args) {
  return ((R (*)(id, SEL, A...))objc_msgSend)(object, selector, args...);
}
void update(id self, SEL cmd, CGRect frame, id view) {
  static const SEL selectors[] = {sel_registerName("window"),sel_registerName("standardWindowButton:"),sel_registerName("isEnabled"),sel_registerName("isHighlighted"),sel_registerName("isKeyWindow"),sel_registerName("isMainWindow"),sel_registerName("backingScaleFactor"),sel_registerName("effectiveAppearance"),sel_registerName("bestMatchFromAppearancesWithNames:"),sel_registerName("isEqualToString:"),sel_registerName("layer"),sel_registerName("unsignedIntValue"),sel_registerName("contents"),sel_registerName("setContents:"),sel_registerName("setContentsScale:"),sel_registerName("setContentsGravity:"),sel_registerName("setMasksToBounds:"),sel_registerName("retain"),sel_registerName("arrayWithObjects:count:"),sel_registerName("numberWithUnsignedInt:")};
  if (!enabled || !view)
    return ((void (*)(id, SEL, CGRect, id))realUpdate)(self, cmd, frame, view);
  id window = send(view, selectors[0]);
  int kind = -1;
  id cachedKind = objc_getAssociatedObject(view, &kindKey);
  if (window && cachedKind) kind = (int)send<unsigned>(cachedKind, selectors[11]);
  else if (window) {
    if (view == send(window, selectors[1], 0L)) kind = 0;
    else if (view == send(window, selectors[1], 1L)) kind = 1;
    else if (view == send(window, selectors[1], 2L)) kind = 2;
  }
  if (kind < 0)
    return ((void (*)(id, SEL, CGRect, id))realUpdate)(self, cmd, frame, view);
  if (!cachedKind) {
    static std::array<id, 3> values = [] {
      std::array<id, 3> result{};
      for (unsigned i = 0; i < result.size(); ++i) result[i] = send(send(cls("NSNumber"), selectors[19], i), selectors[17]);
      return result;
    }();
    objc_setAssociatedObject(view, &kindKey, values[kind], OBJC_ASSOCIATION_RETAIN_NONATOMIC);
  }
  track(view);
  unsigned state;
  bool hovered = objc_getAssociatedObject(view, &hoverKey) != nil;
  if (!send<bool>(view, selectors[2])) state = 4;
  else if (hovered && send<bool>(self, selectors[3])) state = 3;
  else if (hovered) state = 2;
  else if (send<bool>(window, selectors[4]) || send<bool>(window, selectors[5])) state = 0;
  else state = 1;
  double scale = send<double>(window, selectors[6]);
  // Dark buttons (OxygenDark.colors) when the window is in dark appearance; AppKit
  // updates the widget's layer again when the appearance changes.
  static id names = [] { // (not the variadic initWithObjects: through a fixed-argument msg)
    id list[] = {str("NSAppearanceNameAqua"), str("NSAppearanceNameDarkAqua")};
    return send(send(cls("NSArray"), selectors[18], list, 2UL), selectors[17]);
  }();
  id best = send(send(view, selectors[7]), selectors[8], names);
  static id darkName = send(str("NSAppearanceNameDarkAqua"), selectors[17]);
  bool dark = send<bool>(best, selectors[9], darkName);
  if (reverseScheme(window, view)) // AppKit's translucent titlebar: use the other colour set
    dark = !dark;
  auto img = image(kind, state, dark, scale > 1);
  if (!img)
    return ((void (*)(id, SEL, CGRect, id))realUpdate)(self, cmd, frame, view);
  id layer = send(view, selectors[10]);
  unsigned index = ((kind * 5 + state) * 2 + dark) * 2 + (scale > 1);
  // No allocation, disk access or layer transaction when AppKit repeats a state.
  auto drawn = objc_getAssociatedObject(view, &drawnKey);
  if (drawn && send<unsigned>(drawn, selectors[11]) == index && send(layer, selectors[12]) == (id)img) return;
  static std::array<id, 60> values = [] {
    std::array<id, 60> result{};
    for (unsigned i = 0; i < result.size(); ++i) result[i] = send(send(cls("NSNumber"), selectors[19], i), selectors[17]);
    return result;
  }();
  objc_setAssociatedObject(view, &drawnKey, values[index], OBJC_ASSOCIATION_RETAIN_NONATOMIC);
  send<void>(layer, selectors[13], (id)img);
  send<void>(layer, selectors[14], scale > 1 ? 2.0 : 1.0);
  send<void>(layer, selectors[15], ([] { static id v = send(str("center"), selectors[17]); return v; })()); // 20 pt slab over the 14 pt widget
  send<void>(layer, selectors[16], false);
}

void redrawAll() {
  id windows = msg(msg(cls("NSApplication"), "sharedApplication"), "windows");
  for (unsigned long i = 0, n = msg<unsigned long>(windows, "count"); i < n; i++) {
    id w = msg(windows, "objectAtIndex:", i);
    for (long b = 0; b < 3; b++)
      if (id button = msg(w, "standardWindowButton:", b)) {
        if (!enabled) {
          if (id area = objc_getAssociatedObject(button, &trackedKey)) msg<void>(button, "removeTrackingArea:", area);
          objc_setAssociatedObject(button, &trackedKey, nil, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
          objc_setAssociatedObject(button, &hoverKey, nil, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
          objc_setAssociatedObject(button, &drawnKey, nil, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
          objc_setAssociatedObject(button, &kindKey, nil, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
        }
        if (!enabled)
          if (id layer = msg(button, "layer")) {
            msg<void>(layer, "setContents:", (id) nullptr);
            msg<void>(layer, "setContentsGravity:", str("resize"));
          }
        redraw(button);
      }
  }
}

bool install() {
  updateMethod = class_getInstanceMethod(objc_getClass("_NSThemeWidgetCell"),
                                         sel_registerName("updateLayerWithFrame:inView:"));
  if (!updateMethod)
    return false;
  char name[64];
  snprintf(name, sizeof name, "MAK4ButtonTracker_%lx", (unsigned long)(uintptr_t)&install);
  if (!tracker) {
  tracker = objc_allocateClassPair(objc_getClass("NSObject"), name, 0);
  class_addMethod(tracker, sel_registerName("mouseEntered:"), (IMP)entered, "v@:@");
  class_addMethod(tracker, sel_registerName("mouseExited:"), (IMP)exited, "v@:@");
  objc_registerClassPair(tracker);
  }
  // A watcher or earlier loader may already have installed another build.
  // Retire it through its own image, before saving AppKit's original IMP;
  // otherwise restore would expose the older Oxygen hook again.
  for (unsigned attempt = 0; attempt < 16; ++attempt) {
    IMP previous = method_getImplementation(updateMethod);
    Dl_info info{};
    if (!dladdr((void *)previous, &info) || !info.dli_fname) break;
    auto stem = fs::path(info.dli_fname).stem().string();
    if (stem.rfind("window-buttons", 0) != 0 && stem.rfind("buttons-", 0) != 0) break;
    void *old = dlopen(info.dli_fname, RTLD_NOW | RTLD_NOLOAD);
    if (!old) return false;
    auto retire = (const char *(*)(const char *, const char *))dlsym(old, "mak4_buttons_call");
    if (retire) retire("release", "");
    dlclose(old);
    if (method_getImplementation(updateMethod) == previous) return false;
  }
  realUpdate = method_setImplementation(updateMethod, (IMP)update);
  return true;
}
void uninstall() {
  if (installed && method_getImplementation(updateMethod) == (IMP)update) method_setImplementation(updateMethod, realUpdate);
  installed = false;
}
} // namespace

// args: set ASSETDIR | restore | verify
void runtime::handle(const std::vector<std::string> &args, std::ostringstream &out) {
  need(!args.empty(), "usage: set ASSETDIR | restore | verify");
  if (args[0] == "set") {
    need(args.size() == 2, "set needs the button image directory");
    if (enabled && assets == args[1] && installed && method_getImplementation(updateMethod) == (IMP)update) {
      out << "PASS: window buttons are Oxygen's (already applied).\n"; return;
    }
    clearImages(); assets = args[1];
    need(image(0, 0, false, true) != nullptr, "No Oxygen button images in " + assets);
    if (!installed) installed = install();
    need(installed, "Unsupported AppKit: no _NSThemeWidgetCell updateLayerWithFrame:inView:");
    enabled = true;
    redrawAll();
    out << "PASS: window buttons are Oxygen's.\n";
  } else if (args[0] == "restore") {
    enabled = false;
    redrawAll();
    uninstall(); clearImages();
    out << "PASS: window buttons are macOS's again.\n";
  } else if (args[0] == "verify") {
    need(enabled && installed && method_getImplementation(updateMethod) == (IMP)update, "Window buttons are macOS's");
    out << "PASS: window buttons are Oxygen's (" << assets << ").\n";
  } else
    throw std::runtime_error("Unknown command: " + args[0]);
}
void runtime::release() {
  enabled = false; redrawAll(); uninstall(); clearImages();
}

// Native workers and LLDB callers share the same entry point. AppKit mutations
// always happen on the main queue; replies belong to the calling thread.
extern "C" __attribute__((visibility("default"))) const char *mak4_buttons_call(const char *command,
                                                                                 const char *arg) {
  thread_local std::string reply;
  struct Call { const char *command, *arg; std::string *reply; } call{command, arg, &reply};
  auto perform = [](void *context) {
    auto &c = *static_cast<Call *>(context);
    void *pool = msg(cls("NSAutoreleasePool"), "new");
    try {
      std::ostringstream out;
      if (!strcmp(c.command, "release")) { runtime::release(); out << "PASS: released window buttons.\n"; }
      else {
        std::vector<std::string> args{c.command};
        if (c.arg && *c.arg) args.emplace_back(c.arg);
        runtime::handle(args, out);
      }
      *c.reply = out.str();
    } catch (const std::exception &e) { *c.reply = std::string("ERROR: ") + e.what() + "\n"; }
    msg<void>((id)pool, "drain");
  };
  if (pthread_main_np()) perform(&call);
  else dispatch_sync_f(dispatch_get_main_queue(), &call, perform);
  return reply.c_str();
}
