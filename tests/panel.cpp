// The integrated panel's geometry and Oxygen background, without a display.
// Geometry follows Plasma 6.4.6 (panelview.cpp, Panel.qml, containments/panel
// main.qml, kwin shadowitem.cpp) for the full-width top edge. The renderer runs
// on generated artwork with one colour per piece kind, so pixels are exact.
#include "../src/menubar/panel-geometry.h"
#include "../src/menubar/panel-image.hpp"
#include "../src/dock/frame.hpp"
#include "check.hpp"
#include <unistd.h>

namespace geometry {

static bool same(mak4_panel_rect a, mak4_panel_rect b) { return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h; }
static bool same(mak4_panel_insets a, mak4_panel_insets b) { return a.left == b.left && a.top == b.top && a.right == b.right && a.bottom == b.bottom; }
static bool near(mak4_panel_rectf a, mak4_panel_rectf b) {
    return std::fabs(a.x - b.x) < 1e-9 && std::fabs(a.y - b.y) < 1e-9 && std::fabs(a.w - b.w) < 1e-9 && std::fabs(a.h - b.h) < 1e-9;
}

static const mak4_panel_rect screen{0, 0, 1440, 900};
static const mak4_panel_insets oxygen{6, 6, 6, 6}; // Oxygen north fixed margins

static mak4_panel_config panel(int thickness, bool floating, double floatingness = 1) {
    mak4_panel_config c = mak4_panel_default_config;
    c.thickness = thickness;
    c.floating = floating;
    c.floatingness = floatingness;
    return c;
}

static void docked() {
    check::section("Docked top panel");
    auto g = mak4_panel_layout(panel(48, false), screen, 0, oxygen,0);
    check::that(same(g.window, {0, 0, 1440, 48}) && same(g.frame, {0, 0, 1440, 48}), "window and frame fill the top edge");
    check::equal(g.borders, unsigned(MAK4_PANEL_BOTTOM), "only the desktop-facing border is drawn");
    // spacing = (48 - 22) / 2 = 13; along: min(13, 6 + 4), across: min(13, 6).
    check::that(same(g.content, {10, 6, 10, 6}), "48 pt insets: fixed margin + smallSpacing along, fixed margin across");
    check::that(same(mak4_panel_layout(panel(24, false), screen, 0, oxygen,0).content, {1, 1, 1, 1}), "24 pt insets: spacingAtMinSize (24 - 22) / 2 = 1 limits all four");
    check::equal(mak4_panel_layout(panel(10, false), screen, 0, oxygen,0).window.h, 20, "thickness has KDE's 20 pt minimum");
    check::equal(mak4_panel_layout(panel(1000, false), screen, 0, oxygen,0).window.h, 450, "thickness has KDE's half-screen maximum");
    auto second = mak4_panel_layout(panel(48, false), {1440, -200, 1920, 1080}, 0, oxygen,0);
    check::that(same(second.window, {1440, -200, 1920, 48}), "another display uses its own origin and width");
}

static void floating() {
    check::section("Floating and the docking animation");
    auto g = mak4_panel_layout(panel(48, true), screen, 0, oxygen,0);
    check::that(same(g.window, {0, 0, 1440, 64}) && same(g.frame, {8, 8, 1424, 48}), "settled floating panel has an 8 pt gap on every side");
    check::equal(g.borders, unsigned(MAK4_PANEL_ALL_BORDERS), "a floating frame touches no screen edge, so it keeps every border");
    check::that(same(g.content, {18, 14, 18, 14}), "floating insets are the docked insets plus the gap");

    bool coherent = true;
    for (int step = 0; step <= 100; ++step) {
        double f = step / 100.0;
        int gap = int(std::round(8 * f));
        auto a = mak4_panel_layout(panel(48, true, f), screen, 0, oxygen,0);
        coherent &= same(a.frame, {gap, gap, 1440 - 2 * gap, 48}) && a.window.h == 48 + 2 * gap;
        coherent &= a.borders == (gap ? unsigned(MAK4_PANEL_ALL_BORDERS) : unsigned(MAK4_PANEL_BOTTOM));
    }
    check::that(coherent, "for floatingness 0..1: gap = round(8f), body stays 48 pt, borders switch only at gap 0");

    // InCubic t^3 when docking, OutCubic 1-(1-t)^3 when floating, over 200 ms.
    mak4_panel_motion motion{1,1,0};
    mak4_panel_motion_retarget(&motion,true, 1);
    check::that(std::abs(mak4_panel_motion_value(motion,1.1) - (1 - 0.125)) < 1e-9, "docking halfway: 1 - 0.5^3 = 0.875");
    mak4_panel_motion_retarget(&motion,false, 1.1);
    check::that(std::abs(mak4_panel_motion_value(motion,1.1) - 0.875) < 1e-9, "reversing starts from the current floatingness");
    check::that(std::abs(mak4_panel_motion_value(motion,1.2) - (0.875 + 0.125 * 0.875)) < 1e-9, "floating halfway from 0.875: OutCubic 0.875 of the rest");
    check::that(mak4_panel_motion_value(motion,1.4) == 1 && !mak4_panel_motion_active(motion,1.4), "the animation stops at its endpoint");
}

static void shadows() {
    check::section("KWin shadow with Oxygen tiles (16 pt deep, 8 pt hint margins)");
    const mak4_panel_size tiles[8] = {{30, 16}, {16, 16}, {16, 30}, {16, 16}, {30, 16}, {16, 16}, {16, 30}, {16, 16}};
    const mak4_panel_insets hints{8, 8, 8, 8};
    mak4_panel_shadow s = mak4_panel_shadow_layout(mak4_panel_layout(panel(24, false), screen, 0, oxygen,0), tiles, hints);
    check::that(same(s.padding, {0, 0, 0, 8}), "docked: padding only below");
    check::that(near(s.tiles[MAK4_SHADOW_BOTTOM].dest, {0, 16, 1440, 16}) && near(s.tiles[MAK4_SHADOW_BOTTOM].crop, {0, 0, 30, 16}),
                "docked: one stretched bottom tile, half under the panel");
    int drawn = 0;
    for (auto &t : s.tiles) drawn += (t.dest.w > 0 && t.dest.h > 0);
    check::equal(drawn, 1, "docked: no corners or other edges");

    s = mak4_panel_shadow_layout(mak4_panel_layout(panel(24, true), screen, 0, oxygen,0), tiles, hints);
    check::that(same(s.padding, {0, 0, 0, 0}), "floating: the 8 pt gap absorbs the hint margin");
    check::that(near(s.tiles[MAK4_SHADOW_TOP_LEFT].dest, {0, 0, 16, 16}) && near(s.tiles[MAK4_SHADOW_BOTTOM_RIGHT].dest, {1424, 24, 16, 16}),
                "floating: corners sit at the window corners");
    check::that(near(s.tiles[MAK4_SHADOW_TOP].dest, {16, 0, 1408, 16}) && near(s.tiles[MAK4_SHADOW_LEFT].dest, {0, 16, 16, 8}),
                "floating: edges fill between the corners");
    s = mak4_panel_shadow_layout(mak4_panel_layout(panel(20, true), screen, 0, oxygen,0), tiles, hints);
    check::that(near(s.tiles[MAK4_SHADOW_TOP_LEFT].dest, {0, 0, 16, 16}) && near(s.tiles[MAK4_SHADOW_BOTTOM_LEFT].dest, {0, 20, 16, 16}),
                "a 36 pt floating window: top and bottom corners just meet");
}
}

namespace render {

struct Colour { unsigned char r, g, b, a; };
const Colour Center{0, 0, 255, 255}, Edge{255, 0, 0, 255}, Corner{255, 255, 0, 255}, Mask{255, 255, 255, 255};

void solid(const fs::path &file, double w, double h, Colour c) {
    auto ctx = oxygenPanel::context(size_t(w * 2), size_t(h * 2));
    CGContextSetRGBFillColor(ctx, c.r / 255., c.g / 255., c.b / 255., c.a / 255.);
    CGContextFillRect(ctx, CGRectMake(0, 0, w * 2, h * 2));
    auto img = CGBitmapContextCreateImage(ctx);
    CGContextRelease(ctx);
    oxygenPanel::save(img, file);
    CGImageRelease(img);
}

// North frame and mask pieces; names in skip are left out of manifest and directory.
void writeAssets(const fs::path &dir, std::initializer_list<std::string> skip) {
    fs::create_directories(dir);
    std::ofstream m(dir / "pieces.tsv");
    m << "frame\tnorth\t1\nmargins\tnorth\t6\t5\t4\t3\n";
    for (std::string prefix : {"north", "mask-north"})
        for (std::string part : {"center", "top", "bottom", "left", "right", "topleft", "topright", "bottomleft", "bottomright"}) {
            auto name = prefix + "-" + part;
            if (std::find(skip.begin(), skip.end(), name) != skip.end()) continue;
            double w = part == "center" || part == "top" || part == "bottom" ? 5 : 7;
            double h = part == "center" || part == "left" || part == "right" ? 5 : 7;
            Colour c = prefix == "mask-north" ? Mask : part == "center" ? Center : oxygenPanel::corner(part) ? Corner : Edge;
            solid(dir / (name + ".png"), w, h, c);
            m << name << '\t' << w << '\t' << h << '\n';
        }
}

// Pixel at (x, y) points from the image's top-left.
Colour at(CGImageRef img, double scale, double x, double y) {
    auto px = imagePixels(img);
    size_t i = (size_t(y * scale) * CGImageGetWidth(img) + size_t(x * scale)) * 4;
    return {px[i], px[i + 1], px[i + 2], px[i + 3]};
}
bool is(Colour a, Colour b) { return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a; }

CGImageRef image(const fs::path &dir, unsigned borders, double w, double h, double s, std::string &error) {
    return menuPanel::image(dir, "top", borders, w, h, s, error);
}
CGImageRef image(const fs::path &dir, unsigned borders, double w, double h, double s) {
    std::string error;
    auto img = image(dir, borders, w, h, s, error);
    need(img && error.empty(), "panel render failed: " + error);
    return img;
}
bool refused(const fs::path &dir, const char *location, unsigned borders, double w, double h, double s, std::string *message = nullptr) {
    std::string error;
    auto img = menuPanel::image(dir, location, borders, w, h, s, error);
    if (img) CGImageRelease(img);
    if (message) *message = error;
    return !img && !error.empty();
}

void run() {
    auto root = fs::temp_directory_path() / ("mak4-menu-panel-" + std::to_string(getpid()));
    fs::remove_all(root);
    auto dir = root / "oxygen";
    // Shipped Oxygen omits mask-north-bottomright; the frame must still render.
    writeAssets(dir, {"mask-north-bottomright"});

    check::section("Oxygen renderer: borders and pixels");
    oxygenPanel::Assets north(dir, "north");
    check::that(north.pieces.size() == 17 && north.at("mask-north-center").solid && !north.at("mask-north-center").image,
                "17 pieces load; a solid mask centre keeps only its colour");
    bool docked = true, complete = true, sized = true;
    for (double h : {24., 48.})
        for (double s : {1., 2.}) {
            auto d = image(dir, MAK4_PANEL_BOTTOM, 300, h, s);
            sized &= CGImageGetWidth(d) == size_t(300 * s) && CGImageGetHeight(d) == size_t(h * s);
            docked &= is(at(d, s, 1, 1), Center) && is(at(d, s, 150, h - 1), Edge) && is(at(d, s, 1, h - 1), Edge) && is(at(d, s, 150, h - 8), Center);
            CGImageRelease(d);
            auto f = image(dir, MAK4_PANEL_ALL_BORDERS, 300, h, s);
            complete &= is(at(f, s, 1, 1), Corner) && is(at(f, s, 298, h - 1), Corner);
            complete &= is(at(f, s, 150, 1), Edge) && is(at(f, s, 1, h / 2), Edge) && is(at(f, s, 150, h / 2), Center);
            CGImageRelease(f);
        }
    check::that(sized, "image is width x scale by height x scale pixels");
    check::that(docked, "docked: a full-width 7 pt bottom border, no corners (24/48 pt, 1x/2x)");
    check::that(complete, "floating: four corners, four edges and the centre (24/48 pt, 1x/2x)");

    check::section("Oxygen renderer: cache");
    menuPanel::clear();
    auto a = image(dir, MAK4_PANEL_BOTTOM, 400, 24, 2), b = image(dir, MAK4_PANEL_BOTTOM, 400, 24, 2);
    check::that(a == b, "an identical request returns the cached image");
    auto c = image(dir, MAK4_PANEL_ALL_BORDERS, 400, 24, 2), e = image(dir, MAK4_PANEL_BOTTOM, 400, 24, 1);
    check::that(c != a && e != a, "different borders or scale render separately");
    auto d = image(dir, MAK4_PANEL_BOTTOM | 16, 400, 24, 2);
    check::that(d == a, "unknown border bits do not split the cache");
    CGImageRelease(b); CGImageRelease(c); CGImageRelease(d); CGImageRelease(e);
    for (int w = 401; w <= 464; ++w) CGImageRelease(image(dir, MAK4_PANEL_BOTTOM, w, 24, 2));
    auto f = image(dir, MAK4_PANEL_BOTTOM, 400, 24, 2);
    check::that(f != a && is(at(a, 2, 1, 23), Edge), "after eviction the request re-renders; the held image stays intact");
    menuPanel::clear();
    check::that(is(at(f, 2, 1, 1), Center) && is(at(a, 2, 1, 23), Edge), "clear() leaves images held by callers valid");
    auto g = image(dir, MAK4_PANEL_BOTTOM, 400, 24, 2);
    check::that(g != f, "after clear() nothing stale is returned");
    CGImageRelease(a); CGImageRelease(f); CGImageRelease(g);

    check::section("Resizable mask cache recovery");
    std::string maskError;
    auto retry = root / "retry";
    auto failedMask = menuPanel::stretchMask(retry, "top", MAK4_PANEL_ALL_BORDERS, 400, 24, 2, maskError);
    check::that(!failedMask && !maskError.empty(), "a missing mask asset set fails without committing an image");
    writeAssets(retry, {});
    auto fullMask = menuPanel::mask(retry, "top", MAK4_PANEL_ALL_BORDERS, 400, 24, 2, maskError);
    auto smallMask = menuPanel::stretchMask(retry, "top", MAK4_PANEL_ALL_BORDERS, 400, 24, 2, maskError);
    auto sameMask = menuPanel::stretchMask(retry, "top", MAK4_PANEL_ALL_BORDERS, 400, 24, 2, maskError);
    check::that(fullMask && smallMask && maskError.empty() && CGImageGetWidth(smallMask) < CGImageGetWidth(fullMask),
                "later valid assets recover with separate full and compact mask entries");
    check::that(sameMask == smallMask, "unchanged mask requests retain the compact cached image");
    menuPanel::clear();
    check::that(CGImageGetHeight(smallMask) == 48, "clearing leaves a consumer's compact mask valid");
    CGImageRelease(fullMask); CGImageRelease(smallMask); CGImageRelease(sameMask);

    check::section("Oxygen renderer: margins and invalid input");
    double m[4];
    std::string error;
    check::that(menuPanel::margins(dir, "top", m, error) && m[0] == 6 && m[1] == 5 && m[2] == 4 && m[3] == 3 && error.empty(),
                "fixed margins come from the manifest");
    check::that(refused(dir, "top", MAK4_PANEL_BOTTOM, 0, 24, 2), "zero width is refused");
    check::that(refused(dir, "top", MAK4_PANEL_BOTTOM, 300, 24, 3), "scale 3 is refused");
    check::that(refused(dir, "top", MAK4_PANEL_ALL_BORDERS, 300, 10, 2), "a complete frame thinner than its corners is refused");
    check::that(refused(dir, "left", MAK4_PANEL_BOTTOM, 300, 24, 2), "an unknown location is refused");
    check::that(refused(root / "missing", "top", MAK4_PANEL_BOTTOM, 300, 24, 2), "a missing asset directory is refused");
    auto broken = root / "broken";
    writeAssets(broken, {"north-bottom"});
    std::string message;
    check::that(refused(broken, "top", MAK4_PANEL_BOTTOM, 300, 24, 2, &message) && message.find("north-bottom") != std::string::npos,
                "a missing required piece is named in the error");
    menuPanel::clear();
    fs::remove_all(root);
}
}

namespace geometry {
static void popups() {
    check::section("Popup edge");
    auto c = panel(48, false);
    check::equal(mak4_panel_geometry_popup_edge(c.location, mak4_panel_layout(c, screen, 0, oxygen,0), false), 48, "a docked panel's popups meet its window edge");
    c = panel(48, true);
    auto g = mak4_panel_layout(c, screen, 0, oxygen,0);
    // window 8+48+8; the applet area ends min(13, 6) below the frame: 64 - 14 + 8.
    check::equal(mak4_panel_geometry_popup_edge(c.location, g, true), 58, "floating applets: largeSpacing beyond the applet area");
    check::equal(mak4_panel_geometry_popup_edge(c.location, g, false), 64, "a floating panel without floating applets: its window edge");
    c.location = MAK4_PANEL_LOCATION_BOTTOM;
    g = mak4_panel_layout(c, screen, 0, oxygen,0);
    check::equal(mak4_panel_geometry_popup_edge(c.location, g, true), 900 - 64 + 14 - 8, "bottom panel: above the applet area");
    check::equal(mak4_panel_geometry_popup_edge(c.location, g, false), 900 - 64, "bottom panel: its window edge");
}
}

int main() {
    geometry::popups();
    geometry::docked();
    geometry::floating();
    geometry::shadows();
    if (runCli("panel-test", render::run)) return 1;
    return check::finish("Panel");
}
