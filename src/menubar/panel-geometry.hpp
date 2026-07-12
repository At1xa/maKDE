// Plasma 6 panel geometry (plasma-workspace/plasma-desktop 6.4.6), for horizontal panels:
// where the window goes, which part of it the panel background fills, which FrameSvg borders
// it paints and where applets go. Integer logical pixels, y down from the screen's top, as in
// Qt. No AppKit: the same answer is computed by every owner from the same configuration.
#pragma once
#include <algorithm>
#include <cmath>
namespace kdePanel {
enum Border : unsigned { TopBorder = 1, BottomBorder = 2, LeftBorder = 4, RightBorder = 8, AllBorders = 15 };
enum class Location { Top, Bottom };
enum class Length { Fill, Fit, Custom };   // PanelView::LengthMode
enum class Align { Left, Center, Right };  // PanelView::alignment
struct Rect { int x = 0, y = 0, w = 0, h = 0; };
struct Insets { int left = 0, top = 0, right = 0, bottom = 0; };
struct Config {
  Location location = Location::Top;
  int thickness = 24;
  Length length = Length::Fill;
  Align align = Align::Center; // PanelView m_alignment default
  int offset = 0;              // custom length only
  int minLength = 0, maxLength = 0; // 0: the screen's width
  bool floating = false;
  double floatingness = 1;
};
constexpr int minimumSize = 10;    // panelview.cpp MINSIZE
constexpr int floatingGap = 8;     // Panel.qml: a theme without a "floating" prefix (Oxygen)
// PanelView::updateFloating(): restart from the current value on reversal.
struct FloatingAnimation {
  double from=1, target=1, started=0;
  static constexpr double duration=.2;
  double value(double now) const {
    double t=std::clamp((now-started)/duration,0.0,1.0);
    double eased=from>target?t*t*t:1-std::pow(1-t,3);
    return from+(target-from)*eased;
  }
  void retarget(bool docked,double now) { from=value(now);target=docked?0:1;started=now; }
  bool active(double now) const { return from!=target && now<started+duration; }
};
constexpr int smallSpacing = 4;    // Kirigami.Units.smallSpacing
constexpr int largeSpacing = 8;    // Kirigami.Units.largeSpacing
constexpr int smallMediumIcon = 22; // Kirigami.Units.iconSizes.smallMedium
struct Geometry {
  Rect window;      // the panel window, floating gaps included
  Rect frame;       // the FrameSvg background inside it (window coordinates)
  unsigned borders; // KSvg::FrameSvg::EnabledBorders
  Insets content;   // applet area inset from the window
};
// PanelConfiguration.qml: Math.max(20, minThickness) .. half the screen height.
inline int thickness(const Config &c, int screenHeight, int minimumDrawing) {
  return std::clamp(c.thickness, std::max(20, minimumDrawing), std::max(std::max(20, minimumDrawing), screenHeight / 2));
}
// screen: the display, y down. fixed: the side prefix's KSvg fixed margins (north/south).
// contentLength: the applets' implicit length, used by the fit and custom modes.
inline Geometry layout(const Config &c, Rect screen, int contentLength, Insets fixed, int minimumDrawing = 0) {
  const int thick = thickness(c, screen.h, minimumDrawing);
  const int gap = c.floating ? int(std::round(floatingGap * std::clamp(c.floatingness,0.0,1.0))) : 0;
  const int total = thick + 2 * gap;            // totalThickness()
  // PanelView::restore(): an offset only with left/right alignment, never negative; lengths in
  // [MINSIZE, side - offset], defaulting to the side.
  const int offset = c.align == Align::Center ? 0 : std::max(0, c.offset);
  const int maxSize = std::max(minimumSize, screen.w - offset);
  const int minLength = std::clamp(c.minLength > 0 ? c.minLength : screen.w, minimumSize, maxSize);
  const int maxLength = std::clamp(c.maxLength > 0 ? c.maxLength : screen.w, minimumSize, maxSize);
  int length = screen.w; // PanelView::preferredSize()
  if (c.length == Length::Fit)
    length = std::max(total, std::min(screen.w, contentLength + 2 * gap));
  else if (c.length == Length::Custom) {
    const int lo = std::max(minimumSize, minLength);
    const int hi = std::max(lo, std::min(maxLength, screen.w - offset));
    length = std::clamp(contentLength + 2 * gap, lo, hi);
  }
  // geometryByDistance(0): QRect integer centre and right edges.
  Geometry g;
  g.window = {0, 0, length, total};
  const int currentOffset = c.length == Length::Custom ? offset : 0;
  if (c.align == Align::Center) g.window.x = screen.x + (screen.w - 1) / 2 + currentOffset - (length - 1) / 2;
  else if (c.align == Align::Right) g.window.x = screen.x + screen.w - currentOffset - length;
  else g.window.x = screen.x + currentOffset;
  g.window.y = c.location == Location::Top ? screen.y : screen.y + screen.h - total;
  // Panel.qml floatingTranslucentItem: the background inside the floating gaps.
  g.frame = {gap, gap, length - 2 * gap, thick};
  // PanelView::updateEnabledBorders(): docked panels drop their own edge, then any border
  // whose side of the background reaches the screen edge.
  unsigned b = AllBorders;
  if (!gap) b &= ~(c.location == Location::Top ? TopBorder : BottomBorder);
  const int left = g.window.x + g.frame.x, top = g.window.y + g.frame.y;
  if (left <= screen.x) b &= ~LeftBorder;
  if (left + g.frame.w >= screen.x + screen.w) b &= ~RightBorder;
  if (top <= screen.y) b &= ~TopBorder;
  if (top + g.frame.h >= screen.y + screen.h) b &= ~BottomBorder;
  g.borders = b;
  // containments/panel main.qml: the drop area is inset by min(spacingAtMinSize, fixed margin +
  // smallSpacing) along the panel, and each applet by min(spacingAtMinSize, fixed margin)
  // across it (unless it fills the area). Fixed margins do not depend on enabled borders.
  const int spacing = std::max(1, thick - smallMediumIcon) / 2;
  g.content = {gap + std::min(spacing, fixed.left + smallSpacing), gap + std::min(spacing, fixed.top),
               gap + std::min(spacing, fixed.right + smallSpacing), gap + std::min(spacing, fixed.bottom)};
  return g;
}
// Where every panel popup meets the panel, as a screen y (Qt, down from the top): libplasma
// PopupPlasmaWindow pads the anchor to the panel window, with CompactApplet.qml's margin of
// Kirigami.Units.largeSpacing beyond the applet area only while the panel prefers floating
// applets (Panel.qml: floating and not covered by a window).
inline int popupEdge(const Config &c, const Geometry &g, bool floatingApplets) {
  if (c.location == Location::Top)
    return floatingApplets ? g.window.y + g.window.h - g.content.bottom + largeSpacing : g.window.y + g.window.h;
  return floatingApplets ? g.window.y + g.content.top - largeSpacing : g.window.y;
}
// KWin's panel shadow (plasma-workspace PanelShadows + kwin ShadowItem::buildQuads, 6.4.6).
// Tiles are ordered top, topright, right, bottomright, bottom, bottomleft, left, topleft as in
// PanelShadows::setupTiles(). Rectangles are in window coordinates (y down) and may extend
// outside the window; KWin stacks them below the window without clipping, so the inner part
// shows through a translucent panel. Corners are cropped from their outer corner, edges are
// stretched along their length and cropped across it.
struct Size { double w = 0, h = 0; };
struct RectF { double x = 0, y = 0, w = 0, h = 0; bool valid() const { return w > 0 && h > 0; } };
struct ShadowTile { RectF dest; RectF crop; }; // crop: source part in tile points (x,y,w,h)
enum ShadowElement { ShadowTop, ShadowTopRight, ShadowRight, ShadowBottomRight, ShadowBottom, ShadowBottomLeft, ShadowLeft, ShadowTopLeft };
struct Shadow { ShadowTile tiles[8]; Insets padding; };
// tiles: the theme's shadow-* sizes; hints: shadow-hint-*-margin (negative when absent);
// g: the panel geometry (its floating gaps are the negative extra padding of Panel.qml).
inline Shadow shadow(const Geometry &g, const Size (&tiles)[8], Insets hints) {
  Shadow out;
  const unsigned b = g.borders;
  auto enabled = [&](int e) {
    switch (e) {
    case ShadowTop: return bool(b & TopBorder);
    case ShadowRight: return bool(b & RightBorder);
    case ShadowBottom: return bool(b & BottomBorder);
    case ShadowLeft: return bool(b & LeftBorder);
    case ShadowTopRight: return (b & TopBorder) && (b & RightBorder);
    case ShadowBottomRight: return (b & BottomBorder) && (b & RightBorder);
    case ShadowBottomLeft: return (b & BottomBorder) && (b & LeftBorder);
    default: return (b & TopBorder) && (b & LeftBorder);
    }
  };
  Size s[8];
  for (int e = 0; e < 8; e++) if (enabled(e)) s[e] = tiles[e];
  // PanelShadows: hint margin (else the edge tile's depth) plus Panel.qml's shadow margins,
  // which are minus the floating gaps.
  const Insets extra{-g.frame.x, -g.frame.y, -(g.window.w - g.frame.x - g.frame.w), -(g.window.h - g.frame.y - g.frame.h)};
  auto pad = [&](bool on, int hint, double tile, int more) { return on ? (hint >= 0 ? hint : int(tile)) + more : 0; };
  out.padding = {pad(b & LeftBorder, hints.left, tiles[ShadowLeft].w, extra.left), pad(b & TopBorder, hints.top, tiles[ShadowTop].h, extra.top),
                 pad(b & RightBorder, hints.right, tiles[ShadowRight].w, extra.right), pad(b & BottomBorder, hints.bottom, tiles[ShadowBottom].h, extra.bottom)};
  const RectF outer{-double(out.padding.left), -double(out.padding.top), g.window.w + double(out.padding.left + out.padding.right),
                    g.window.h + double(out.padding.top + out.padding.bottom)};
  const double right = outer.x + outer.w, bottom = outer.y + outer.h;
  const double ml = std::max({s[ShadowTopLeft].w, s[ShadowLeft].w, s[ShadowBottomLeft].w}), mt = std::max({s[ShadowTopLeft].h, s[ShadowTop].h, s[ShadowTopRight].h}),
               mr = std::max({s[ShadowTopRight].w, s[ShadowRight].w, s[ShadowBottomRight].w}), mb = std::max({s[ShadowBottomRight].h, s[ShadowBottom].h, s[ShadowBottomLeft].h});
  auto empty = [](Size z) { return z.w <= 0 || z.h <= 0; };
  RectF tl = empty(s[ShadowTopLeft]) ? RectF{outer.x + ml, outer.y + mt, 0, 0} : RectF{outer.x, outer.y, s[ShadowTopLeft].w, s[ShadowTopLeft].h};
  RectF tr = empty(s[ShadowTopRight]) ? RectF{right - mr, outer.y + mt, 0, 0} : RectF{right - s[ShadowTopRight].w, outer.y, s[ShadowTopRight].w, s[ShadowTopRight].h};
  RectF br = empty(s[ShadowBottomRight]) ? RectF{right - mr, bottom - mb, 0, 0} : RectF{right - s[ShadowBottomRight].w, bottom - s[ShadowBottomRight].h, s[ShadowBottomRight].w, s[ShadowBottomRight].h};
  RectF bl = empty(s[ShadowBottomLeft]) ? RectF{outer.x + ml, bottom - mb, 0, 0} : RectF{outer.x, bottom - s[ShadowBottomLeft].h, s[ShadowBottomLeft].w, s[ShadowBottomLeft].h};
  // ShadowItem distributeHorizontally/Vertically: an overlap is split evenly between the two.
  auto horizontal = [](RectF &l, RectF &r) {
    if (l.x + l.w <= r.x) return;
    const double boundedRight = std::min(l.x + l.w, r.x + r.w), boundedLeft = std::max(l.x, r.x), half = (boundedRight - boundedLeft) / 2;
    l.w = boundedRight - half - l.x; const double newLeft = boundedLeft + half; r.w = r.x + r.w - newLeft; r.x = newLeft;
  };
  auto vertical = [](RectF &t, RectF &u) {
    if (t.y + t.h <= u.y) return;
    const double boundedBottom = std::min(t.y + t.h, u.y + u.h), boundedTop = std::max(t.y, u.y), half = (boundedBottom - boundedTop) / 2;
    t.h = boundedBottom - half - t.y; const double newTop = boundedTop + half; u.h = u.y + u.h - newTop; u.y = newTop;
  };
  horizontal(tl, tr); horizontal(bl, br); vertical(tl, bl); vertical(tr, br);
  RectF top{tl.x + tl.w, outer.y, tr.x - (tl.x + tl.w), s[ShadowTop].h}, rightEdge{right - s[ShadowRight].w, tr.y + tr.h, s[ShadowRight].w, br.y - (tr.y + tr.h)};
  RectF bottomEdge{bl.x + bl.w, bottom - s[ShadowBottom].h, br.x - (bl.x + bl.w), s[ShadowBottom].h}, leftEdge{outer.x, tl.y + tl.h, s[ShadowLeft].w, bl.y - (tl.y + tl.h)};
  horizontal(leftEdge, rightEdge); vertical(top, bottomEdge);
  // Source parts: corners keep their outer corner; edges keep their full length (stretched)
  // and their outer side across.
  out.tiles[ShadowTopLeft] = {tl, {0, 0, tl.w, tl.h}};
  out.tiles[ShadowTopRight] = {tr, {s[ShadowTopRight].w - tr.w, 0, tr.w, tr.h}};
  out.tiles[ShadowBottomRight] = {br, {s[ShadowBottomRight].w - br.w, s[ShadowBottomRight].h - br.h, br.w, br.h}};
  out.tiles[ShadowBottomLeft] = {bl, {0, s[ShadowBottomLeft].h - bl.h, bl.w, bl.h}};
  out.tiles[ShadowTop] = {top, {0, 0, s[ShadowTop].w, top.h}};
  out.tiles[ShadowRight] = {rightEdge, {s[ShadowRight].w - rightEdge.w, 0, rightEdge.w, s[ShadowRight].h}};
  out.tiles[ShadowBottom] = {bottomEdge, {0, s[ShadowBottom].h - bottomEdge.h, s[ShadowBottom].w, bottomEdge.h}};
  out.tiles[ShadowLeft] = {leftEdge, {0, 0, leftEdge.w, s[ShadowLeft].h}};
  return out;
}
}
