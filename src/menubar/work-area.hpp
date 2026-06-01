#pragma once
#import <AppKit/AppKit.h>
#import <objc/runtime.h>
#include <algorithm>
// Work area under the replacement panel, inside each injected application.
// Plasma reserves a normal panel's thickness() and nothing for its floating gaps
// (plasma-workspace shell/panelview.cpp:1543-1571, updateExclusiveZone): a window
// that reaches a floating panel makes it attach instead. AppKit takes the work area
// from -[NSScreen visibleFrame] for zoom, new-window placement and keeping title bars
// reachable, so that frame leaves the panel's strip free. Full-screen windows use the
// screen frame and still cover the panel, like the native menu bar.
namespace workArea {
inline double reserved = 0; // points from the top of every screen; 0: unchanged
inline IMP original = nullptr;
inline NSRect visibleFrame(id self, SEL command) {
  NSRect frame = ((NSRect (*)(id, SEL))original)(self, command);
  if (reserved <= 0) return frame;
  double top = NSMaxY(((NSScreen *)self).frame) - reserved;
  if (NSMaxY(frame) > top) frame.size.height = std::max(0.0, top - NSMinY(frame));
  return frame;
}
// height > 0 installs the hook (or changes the reservation); 0 restores AppKit's own.
inline void reserve(double height) {
  reserved = std::max(0.0, height);
  Method method = class_getInstanceMethod(NSScreen.class, @selector(visibleFrame));
  if (!method) return;
  if (reserved > 0 && !original) original = method_setImplementation(method, (IMP)visibleFrame);
  else if (reserved <= 0 && original) { method_setImplementation(method, original); original = nullptr; }
}
}
