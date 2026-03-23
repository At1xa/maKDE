// Oxygen panel frame geometry: Dock (south/west/east) and menu bar (north,
// bottom border only). No Qt or privileged writes; artwork from assets/oxygen-panel.
#include "../src/dock/frame.hpp"
int main() { return runCli("dock-frame-test", [] {
  oxygenPanel::Assets assets("assets/oxygen-panel");
  for (auto side : {"south", "west", "east"}) for (double scale : {1., 2.}) for (double width : {386., 800.}) {
    double w = std::string(side) == "south" ? width : 54, h = std::string(side) == "south" ? 54 : width;
    auto rects = oxygenPanel::layout(assets, side, w, h);
    need(rects.at("topleft").size.width == 7 && rects.at("topleft").size.height == 7, "Oxygen corner size changed");
    double area = 0;
    for (auto &[part, r] : rects) { need(CGRectContainsRect(CGRectMake(0, 0, w, h), r), "Piece outside frame"); area += r.size.width * r.size.height; }
    need(area == w * h, "Nine sections do not cover exactly the frame");
    auto img = oxygenPanel::render(assets, side, w, h, scale);
    need(CGImageGetWidth(img) == w * scale && CGImageGetHeight(img) == h * scale, "Wrong rendered size");
    CGImageRelease(img);
  }
  // Menu bar: a full-width top panel keeps only its bottom border (Plasma's rule).
  auto north = oxygenPanel::layout(assets, "north", 1440, 24, oxygenPanel::BottomBorder);
  need(north.size() == 2 && north.count("center") && north.count("bottom"), "Top panel must have only center and bottom sections");
  need(CGRectEqualToRect(north.at("bottom"), CGRectMake(0, 17, 1440, 7)), "Bottom border must span the full width at native 7pt");
  auto img = oxygenPanel::render(assets, "north", 1440, 24, 2, oxygenPanel::BottomBorder);
  need(CGImageGetWidth(img) == 2880 && CGImageGetHeight(img) == 48, "Wrong menu bar render size");
  CGImageRelease(img);
  // Shipped Oxygen omits mask-north-bottomright; a complete north frame still renders.
  oxygenPanel::Assets northAssets("assets/oxygen-panel", "north");
  need(!northAssets.find("mask-north-bottomright") && !northAssets.find("south-center"), "Filtered north assets must hold only north pieces");
  img = oxygenPanel::render(northAssets, "north", 1440, 24, 2);
  need(CGImageGetWidth(img) == 2880 && CGImageGetHeight(img) == 48, "Wrong complete north frame size");
  CGImageRelease(img);
  bool refused = false;
  try { auto x = oxygenPanel::render(assets, "south", 10, 10, 2); CGImageRelease(x); } catch (const std::exception &) { refused = true; }
  need(refused, "Undersized frame accepted");
  std::cout << "PASS: Dock south/west/east (1x/2x, two lengths) and menu bar north bottom-border and complete frame geometry; exact coverage; invalid size refused.\n";
}); }
