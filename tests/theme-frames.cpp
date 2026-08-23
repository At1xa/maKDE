// Breeze, Breeze Light and Breeze Dark panel frames from build/panel-export, rendered by
// frame.hpp: tiled centres without gaps, KSvg's ordinary path for a frame that does not
// compose over its borders, and each theme's own background colour.
// usage: theme-frames-test DIR=R,G,B...
#include "../src/dock/frame.hpp"
#include "check.hpp"

int main(int argc, char **argv) {
  check::section("Breeze panel frames");
  for (int i = 1; i < argc; i++) {
    std::string arg = argv[i], dir = arg.substr(0, arg.find('='));
    int want[3];
    need(sscanf(arg.c_str() + dir.size() + 1, "%d,%d,%d", &want[0], &want[1], &want[2]) == 3, "usage");
    oxygenPanel::Assets assets(dir, "north");
    auto &center = assets.at("north-center");
    check::that(center.tile || center.solid, (dir + ": the centre is a tile (hint-tile-center)").c_str());
    check::that(!assets.composed.count("north"), (dir + ": Breeze does not compose over its borders").c_str());
    auto m = assets.margins.at("north");
    check::that(m.left == 4 && m.top == 4 && m.right == 4 && m.bottom == 4, (dir + ": FrameSvg margins from hint-SIDE-margin").c_str());
    check::that(assets.insets.count("north") && assets.insets.at("north").left >= 0, (dir + ": insets from hint-SIDE-inset").c_str());
    oxygenPanel::Owned<CGImageRef, CGImageRelease> image(oxygenPanel::render(assets, "north", 803, 48, 2));
    auto px = imagePixels(image);
    size_t w = CGImageGetWidth(image), h = CGImageGetHeight(image);
    // Every pixel inside the borders is painted: tiles leave no gap at odd widths.
    bool covered = true;
    for (size_t y = 10; y < h - 10; y++)
      for (size_t x = 10; x < w - 10; x++)
        covered &= px[(y * w + x) * 4 + 3] != 0;
    check::that(covered, (dir + ": the tiled centre covers the whole frame").c_str());
    size_t c = ((h / 2) * w + w / 2) * 4;
    double a = px[c + 3] / 255.0;
    bool colour = a > 0;
    for (int k = 0; k < 3; k++)
      colour &= std::abs(px[c + k] / a - want[k]) <= 2;
    check::that(colour, (dir + ": the centre has the theme's Window background").c_str());
  }
  check::section("Tiling (QPainter::drawTiledPixmap)");
  {
    // A 3 x 2 pt tile, red in its first column, tiled into a section at (5, 4) of 13 x 7 pt.
    const double scale = 2, height = 20;
    oxygenPanel::Owned<CGContextRef, CGContextRelease> tileContext(oxygenPanel::context(6, 4));
    CGContextSetRGBFillColor(tileContext, 0, 0, 1, 1);
    CGContextFillRect(tileContext, CGRectMake(0, 0, 6, 4));
    CGContextSetRGBFillColor(tileContext, 1, 0, 0, 1);
    CGContextFillRect(tileContext, CGRectMake(0, 0, 2, 4));
    oxygenPanel::Piece piece{CGBitmapContextCreateImage(tileContext), 3, 2};
    piece.tile = true;
    oxygenPanel::Owned<CGContextRef, CGContextRelease> c(oxygenPanel::context(40, 40));
    oxygenPanel::draw(c, piece, CGRectMake(5, 4, 13, 7), height, scale);
    oxygenPanel::Owned<CGImageRef, CGImageRelease> out(CGBitmapContextCreateImage(c));
    auto px = imagePixels(out);
    auto at = [&](double x, double y) { // top-left points to the pixel's red and alpha
      size_t i = (size_t(y * scale) * 40 + size_t(x * scale)) * 4;
      return std::pair<int, int>(px[i], px[i + 3]);
    };
    bool phase = true;
    for (double x = 5.25; x < 18; x += 0.5)
      phase &= (at(x, 6).first > 128) == (std::fmod(x - 5, 3) < 1);
    check::that(phase, "tiles repeat from the section's top-left at their natural size");
    check::that(at(17.75, 10.75).second == 255 && at(18.25, 6).second == 0 && at(4.75, 6).second == 0 &&
                    at(10, 11.25).second == 0,
                "tiles fill the section and are clipped to it");
    CGImageRelease(piece.image);
  }
  return check::finish("Theme frames");
}
