// Panel unit checks without a display: Plasma 6.4.6 geometry, borders and KWin shadow quads
// (panelview.cpp, Panel.qml, containments/panel main.qml, kwin shadowitem.cpp), then the
// Oxygen panel renderer with generated artwork (one colour per piece kind).
#include "../src/menubar/panel-geometry.hpp"
#include "../src/menubar/panel-image.hpp"
#include "../src/dock/frame.hpp"
#include <cstdio>
#include <unistd.h>
namespace geometry {
using namespace kdePanel;
using kdePanel::Rect; using kdePanel::Size; using kdePanel::shadow; using kdePanel::Shadow; using kdePanel::Insets; using kdePanel::Config;
static int failures = 0;
static void expect(bool ok, const char *what) { if (!ok) { printf("FAIL: %s\n", what); ++failures; } }
static bool same(Rect a, Rect b) { return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h; }
static bool same(Insets a, Insets b) { return a.left == b.left && a.top == b.top && a.right == b.right && a.bottom == b.bottom; }
int run() {
  const Rect screen{0, 0, 1440, 900};
  const Insets oxygen{6, 6, 6, 6}; // north/south fixed margins exported from Oxygen
  Config c;
  auto g = layout(c, screen, 0, oxygen);
  expect(same(g.window, {0, 0, 1440, 24}) && same(g.frame, {0, 0, 1440, 24}), "docked top fill fills the top edge");
  expect(g.borders == BottomBorder, "docked full-width top panel paints only its desktop-facing border");
  expect(same(g.content, {1, 1, 1, 1}), "24 px panel: spacingAtMinSize 1 limits every inset");
  c.location = Location::Bottom;
  g = layout(c, screen, 0, oxygen);
  expect(same(g.window, {0, 876, 1440, 24}) && g.borders == TopBorder, "docked bottom panel keeps only its top border");
  c = {}; c.floating = true;
  FloatingAnimation motion;
  motion.retarget(true,1);
  expect(std::abs(motion.value(1.1)-.875)<1e-9,"docking uses InCubic over 200 ms");
  motion.retarget(false,1.1);
  expect(std::abs(motion.value(1.1)-.875)<1e-9,"reversing preserves the current floatingness");
  expect(std::abs(motion.value(1.2)-.984375)<1e-9,"floating uses OutCubic from the interrupted position");
  expect(motion.value(1.4)==1 && !motion.active(1.4),"floating animation stops at its endpoint");
  for(int step=0;step<=100;++step){
    c.floatingness=step/100.0;
    auto animated=layout(c,screen,0,oxygen);
    int gap=int(std::round(8*c.floatingness));
    expect(animated.frame.x==gap && animated.frame.y==gap && animated.window.h==24+2*gap && animated.frame.w==1440-2*gap,"animation keeps body thickness and rounded KDE gaps coherent");
  }
  c.floatingness=1;
  g = layout(c, screen, 0, oxygen);
  expect(same(g.window, {0, 0, 1440, 40}) && same(g.frame, {8, 8, 1424, 24}), "floating adds the 8 px gap on every side");
  expect(g.borders == AllBorders, "a floating panel touches no screen edge, so it keeps all borders");
  expect(same(g.content, {9, 9, 9, 9}), "floating content starts inside the gap");
  c = {}; c.length = Length::Custom; c.align = Align::Center; c.minLength = c.maxLength = 800; c.offset = 300;
  g = layout(c, screen, 0, oxygen);
  expect(same(g.window, {320, 0, 800, 24}), "centred custom length uses QRect::moveCenter and ignores the offset");
  expect(g.borders == (BottomBorder | LeftBorder | RightBorder), "a shorter docked panel draws its free ends");
  c.align = Align::Left; c.offset = 100;
  g = layout(c, screen, 0, oxygen);
  expect(g.window.x == 100 && g.borders == (BottomBorder | LeftBorder | RightBorder), "left offset moves the panel off the edge");
  c.offset = 0;
  g = layout(c, screen, 0, oxygen);
  expect(g.window.x == 0 && g.borders == (BottomBorder | RightBorder), "left-aligned panel at the edge drops its left border");
  c.align = Align::Right; c.offset = 50;
  g = layout(c, screen, 0, oxygen);
  expect(g.window.x == 590 && g.borders == (BottomBorder | LeftBorder | RightBorder), "right alignment measures the offset from the right edge");
  c = {}; c.length = Length::Custom;
  expect(c.align == Align::Center && layout(c, screen, 300, oxygen).window.x == 0, "Plasma's default alignment is centre");
  c.align = Align::Left;
  expect(layout(c, screen, 300, oxygen).window.w == 1440, "custom lengths default to the screen width, as in restore()");
  c.minLength = 200; c.maxLength = 1000;
  expect(layout(c, screen, 300, oxygen).window.w == 300, "custom length follows content between min and max");
  expect(layout(c, screen, 2000, oxygen).window.w == 1000 && layout(c, screen, 5, oxygen).window.w == 200, "custom length is clamped");
  c.offset = 900;
  expect(layout(c, screen, 2000, oxygen).window.w == 540, "maximum length stops at the screen edge after the offset");
  c = {}; c.length = Length::Fit;
  expect(layout(c, screen, 300, oxygen).window.w == 300 && layout(c, screen, 3, oxygen).window.w == 24, "fit content, never shorter than the thickness");
  c.floating = true;
  expect(layout(c, screen, 300, oxygen).window.w == 316, "fit content includes the floating gaps");
  c = {}; c.thickness = 10;
  expect(layout(c, screen, 0, oxygen).window.h == 20, "thickness has KDE's 20 px minimum");
  c.thickness = 1000;
  expect(layout(c, screen, 0, oxygen).window.h == 450, "thickness has KDE's half-screen maximum");
  c.thickness = 44;
  expect(same(layout(c, screen, 0, oxygen).content, {10, 6, 10, 6}), "44 px: fixed margins (+ smallSpacing along the panel) below spacingAtMinSize");
  Rect second{1440, -200, 1920, 1080};
  c = {};
  g = layout(c, second, 0, oxygen);
  expect(same(g.window, {1440, -200, 1920, 24}) && g.borders == BottomBorder, "other displays use their own origin");
  // KWin shadow with Oxygen's tiles: 16 pt deep (30 pt edges, 16 pt corners), 8 pt hint margins.
  const Size tiles[8] = {{30, 16}, {16, 16}, {16, 30}, {16, 16}, {30, 16}, {16, 16}, {16, 30}, {16, 16}};
  auto near = [](RectF a, RectF b) { return std::fabs(a.x - b.x) < 1e-9 && std::fabs(a.y - b.y) < 1e-9 && std::fabs(a.w - b.w) < 1e-9 && std::fabs(a.h - b.h) < 1e-9; };
  c = {};
  Shadow sh = shadow(layout(c, screen, 0, oxygen), tiles, {8, 8, 8, 8});
  expect(sh.padding.bottom == 8 && sh.padding.top == 0 && sh.padding.left == 0 && sh.padding.right == 0, "docked top: shadow padding only below");
  expect(near(sh.tiles[ShadowBottom].dest, {0, 16, 1440, 16}) && near(sh.tiles[ShadowBottom].crop, {0, 0, 30, 16}), "docked top: one stretched bottom tile, half under the panel");
  int drawn = 0; for (auto &t : sh.tiles) drawn += t.dest.valid();
  expect(drawn == 1, "docked top: no corners or other edges");
  c.floating = true;
  sh = shadow(layout(c, screen, 0, oxygen), tiles, {8, 8, 8, 8});
  expect(sh.padding.left == 0 && sh.padding.top == 0 && sh.padding.right == 0 && sh.padding.bottom == 0, "floating: the gap absorbs the hint margin");
  expect(near(sh.tiles[ShadowTopLeft].dest, {0, 0, 16, 16}) && near(sh.tiles[ShadowBottomRight].dest, {1424, 24, 16, 16}), "floating: corners at the window corners");
  expect(near(sh.tiles[ShadowTop].dest, {16, 0, 1408, 16}) && near(sh.tiles[ShadowLeft].dest, {0, 16, 16, 8}), "floating: edges between the corners");
  // A thin floating panel: top and bottom corners overlap vertically and are split evenly.
  c.thickness = 20;
  sh = shadow(layout(c, screen, 0, oxygen), tiles, {8, 8, 8, 8});
  expect(near(sh.tiles[ShadowTopLeft].dest, {0, 0, 16, 16}) && near(sh.tiles[ShadowBottomLeft].dest, {0, 20, 16, 16}), "36 pt window: corners just meet");
  c.floating = false; c.length = Length::Custom; c.align = Align::Center; c.minLength = c.maxLength = 600;
  sh = shadow(layout(c, screen, 0, oxygen), tiles, {8, 8, 8, 8});
  expect(sh.padding.left == 8 && sh.padding.right == 8 && sh.padding.bottom == 8 && sh.padding.top == 0, "docked custom length: shadow on both free ends and below");
  expect(near(sh.tiles[ShadowBottomLeft].dest, {-8, 12, 16, 16}) && near(sh.tiles[ShadowLeft].dest, {-8, 0, 16, 12}) && near(sh.tiles[ShadowLeft].crop, {0, 0, 16, 30}),
         "docked custom length: bottom-left corner and stretched left edge");
  if (!failures) puts("PASS: Plasma 6 panel geometry: fill/fit/custom length, alignment, offset, floating gaps, screen-contact borders, thickness limits, applet insets.");
  return failures ? 1 : 0;
}
}
namespace {
struct Colour { unsigned char r, g, b, a; };
const Colour Center{0, 0, 255, 255}, Edge{255, 0, 0, 255}, Corner{255, 255, 0, 255}, Mask{255, 255, 255, 255};
void solid(const fs::path &file, double w, double h, Colour c) {
  auto ctx = oxygenPanel::context(size_t(w * 2), size_t(h * 2));
  CGContextSetRGBFillColor(ctx, c.r / 255., c.g / 255., c.b / 255., c.a / 255.);
  CGContextFillRect(ctx, CGRectMake(0, 0, w * 2, h * 2));
  auto img = CGBitmapContextCreateImage(ctx); CGContextRelease(ctx);
  oxygenPanel::save(img, file); CGImageRelease(img);
}
// Writes a frame for each side. Skipped pieces stay in neither manifest nor directory.
void writeAssets(const fs::path &dir, std::initializer_list<const char *> sides, std::initializer_list<std::string> skip) {
  fs::create_directories(dir);
  std::ofstream m(dir / "pieces.tsv");
  for (std::string side : sides) {
    m << "frame\t" << side << "\t1\n" << "margins\t" << side << "\t6\t5\t4\t3\n";
    for (std::string prefix : {side, "mask-" + side})
      for (std::string part : {"center", "top", "bottom", "left", "right", "topleft", "topright", "bottomleft", "bottomright"}) {
        auto name = prefix + "-" + part;
        if (std::find(skip.begin(), skip.end(), name) != skip.end()) continue;
        double w = part == "center" || part == "top" || part == "bottom" ? 5 : 7, h = part == "center" || part == "left" || part == "right" ? 5 : 7;
        bool mask = prefix != side;
        solid(dir / (name + ".png"), w, h, mask ? Mask : part == "center" ? Center : oxygenPanel::corner(part) ? Corner : Edge);
        m << name << '\t' << w << '\t' << h << '\n';
      }
  }
}
// Pixel at (x, y) in points from the top-left of the image.
Colour at(CGImageRef img, double scale, double x, double y) {
  auto px = imagePixels(img); size_t i = (size_t(y * scale) * CGImageGetWidth(img) + size_t(x * scale)) * 4;
  return {px[i], px[i + 1], px[i + 2], px[i + 3]};
}
bool is(Colour a, Colour b) { return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a; }
// The two shapes a top/bottom panel commonly takes: docked full width (only the desktop-facing
// border) and a complete frame (floating or not touching any screen edge).
unsigned borders(const char *edge, bool full) {
  return full ? oxygenPanel::AllBorders : std::string(edge) == "top" ? oxygenPanel::BottomBorder : oxygenPanel::TopBorder;
}
CGImageRef panel(const fs::path &dir, const char *edge, bool full, double w, double h, double s) {
  std::string error = "stale";
  auto img = menuPanel::image(dir, edge, borders(edge, full), w, h, s, error);
  need(img && error.empty(), std::string("Panel failed: ") + edge + ": " + error);
  need(CGImageGetWidth(img) == size_t(w * s) && CGImageGetHeight(img) == size_t(h * s), "Wrong panel pixel size");
  return img;
}
std::string failure(const fs::path &dir, const char *edge, bool full, double w, double h, double s) {
  std::string error;
  auto img = menuPanel::image(dir, edge, borders(edge, full), w, h, s, error);
  if (img) CGImageRelease(img);
  need(!img && !error.empty(), std::string("Invalid request accepted: ") + edge);
  return error;
}
}
int main() { if (geometry::run()) return 1; return runCli("panel-test", [] {
  auto root = fs::temp_directory_path() / ("mak4-menu-panel-" + std::to_string(getpid()));
  fs::remove_all(root);
  auto dir = root / "oxygen";
  writeAssets(dir, {"north", "south", "west"}, {"mask-north-bottomright"});

  // Filtered assets: one direction plus its masks; solid centers keep only their colour.
  oxygenPanel::Assets north(dir, "north");
  for (auto &[name, p] : north.pieces) need(name.rfind("north-", 0) == 0 || name.rfind("mask-north-", 0) == 0, "Unrelated piece loaded: " + name);
  need(north.pieces.size() == 17 && north.at("mask-north-center").solid && !north.at("mask-north-center").image, "Solid mask center kept its bitmap");
  need(oxygenPanel::Assets(dir).pieces.size() == 17 + 18 + 18, "Unfiltered assets must keep every side");

  for (double h : {24., 48.}) for (double s : {1., 2.}) {
    // Top separator: only the desktop-facing (bottom) border, full width.
    auto top = panel(dir, "top", false, 300, h, s);
    need(is(at(top, s, 1, 1), Center) && is(at(top, s, 150, h - 1), Edge) && is(at(top, s, 1, h - 1), Edge), "Top separator must be a full-width bottom border");
    need(is(at(top, s, 150, h - 8), Center), "Top separator border must be the native 7pt");
    // Bottom separator mirrors it.
    auto bottom = panel(dir, "bottom", false, 300, h, s);
    need(is(at(bottom, s, 150, 1), Edge) && is(at(bottom, s, 150, h - 1), Center), "Bottom separator must be a top border");
    // Complete frames: four corners and edges; the absent north mask corner is valid.
    for (auto edge : {"top", "bottom"}) {
      auto full = panel(dir, edge, true, 300, h, s);
      need(is(at(full, s, 1, 1), Corner) && is(at(full, s, 298, h - 1), Corner), "Complete frame corners missing");
      need(is(at(full, s, 150, 1), Edge) && is(at(full, s, 1, h / 2), Edge) && is(at(full, s, 150, h / 2), Center), "Complete frame edges or center wrong");
      CGImageRelease(full);
    }
    CGImageRelease(top); CGImageRelease(bottom);
  }

  // Immutable cache: same parameters share one image; any parameter change does not.
  menuPanel::clear();
  auto a = panel(dir, "top", false, 400, 24, 2), b = panel(dir, "top", false, 400, 24, 2);
  need(a == b, "Identical request was re-rendered");
  auto c = panel(dir, "top", true, 400, 24, 2), e = panel(dir, "top", false, 400, 24, 1);
  std::string error;
  auto d = menuPanel::image(dir, "top", oxygenPanel::BottomBorder | 16, 400, 24, 2, error);
  need(c != a && e != a, "Distinct parameters shared an image");
  need(d == a, "Unknown border bits must not split the cache");
  CGImageRelease(b); CGImageRelease(c); CGImageRelease(d); CGImageRelease(e);
  // Eviction keeps caller retains valid.
  for (double w : {401., 402., 403., 404., 405., 406., 407., 408.}) CGImageRelease(panel(dir, "top", false, w, 24, 2));
  auto f = panel(dir, "top", false, 400, 24, 2);
  need(f != a && is(at(a, 2, 1, 23), Edge), "Evicted image must re-render while the held one stays intact");
  // clear() releases the cache but not callers' images.
  menuPanel::clear();
  need(is(at(f, 2, 1, 1), Center) && is(at(a, 2, 1, 23), Edge), "Held image invalid after clear");
  auto g = panel(dir, "top", false, 400, 24, 2);
  need(g != f, "Cleared cache returned a stale image");
  CGImageRelease(a); CGImageRelease(f); CGImageRelease(g);

  // Invalid geometry, edge, and assets fail with a message; success clears it.
  failure(dir, "top", false, 0, 24, 2);
  failure(dir, "top", false, 300, 24, 3);
  failure(dir, "top", true, 300, 10, 2);
  failure(dir, "left", false, 300, 24, 2);
  failure(dir, "floating", false, 300, 24, 2);
  // A left/right-bordered custom-length panel: corners only where both borders are enabled.
  {
    std::string error;
    auto partial = menuPanel::image(dir, "top", oxygenPanel::BottomBorder | oxygenPanel::LeftBorder, 300, 24, 2, error);
    need(partial && is(at(partial, 2, 1, 23), Corner) && is(at(partial, 2, 1, 1), Edge) && is(at(partial, 2, 298, 23), Edge), "Left border and its corner wrong");
    CGImageRelease(partial);
  }
  // KSvg fixed margins come from the manifest, per side.
  {
    double m[4]; std::string error;
    need(menuPanel::margins(dir, "top", m, error) && m[0] == 6 && m[1] == 5 && m[2] == 4 && m[3] == 3 && error.empty(), "Fixed margins not read");
    need(!menuPanel::margins(dir, "left", m, error) && !error.empty(), "Invalid location accepted for margins");
  }
  failure(root / "missing", "top", false, 300, 24, 2);
  auto broken = root / "broken";
  writeAssets(broken, {"north"}, {"north-bottom"});
  need(failure(broken, "top", false, 300, 24, 2).find("north-bottom") != std::string::npos, "Missing required edge must be reported");
  need(failure(broken, "bottom", false, 300, 24, 2).find("south") != std::string::npos, "Missing frame side must be reported");
  CGImageRelease(panel(dir, "top", false, 300, 24, 2));
  menuPanel::clear();
  fs::remove_all(root);
  std::cout << "PASS: Oxygen menu panel border masks (docked, partial, complete; north/south, 24/48pt, 1x/2x); fixed margins; cache reuse, eviction and clear keep held images; filtered assets; invalid input refused.\n";
}); }
