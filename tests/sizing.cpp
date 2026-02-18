#define main appicon_cli_main
#include "../src/appicon.cpp"
#undef main
#include <cassert>

CGRect measured(const Bytes &pixels, int width, int height, int cutoff = 128, size_t offset = 36) {
  int x0 = width, y0 = height, x1 = 0, y1 = 0;
  for (int y = 0; y < height; ++y)
    for (int x = 0; x < width; ++x) {
      if (pixels[offset + (y * width + x) * 4 + 3] >= cutoff) {
        x0 = std::min(x0, x);
        y0 = std::min(y0, y);
        x1 = std::max(x1, x + 1);
        y1 = std::max(y1, y + 1);
      }
    }
  return CGRectMake(x0, y0, x1 - x0, y1 - y0);
}
CGImageRef fixture(int bodyWidth, int bodyHeight) {
  // Uneven source padding catches vertical-origin mistakes in CoreGraphics.
  int w = bodyWidth + 12, h = bodyHeight + 24;
  Bytes pixels(w * h * 4);
  for (int y = 4; y < 4 + bodyHeight; ++y)
    for (int x = 3; x < 3 + bodyWidth; ++x) {
      pixels[(y * w + x) * 4] = 255;
      pixels[(y * w + x) * 4 + 3] = 255;
    }
  auto cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
  auto ctx =
      CGBitmapContextCreate(pixels.data(), w, h, 8, w * 4, cs, kCGImageAlphaPremultipliedLast);
  auto im = CGBitmapContextCreateImage(ctx);
  CGContextRelease(ctx);
  CGColorSpaceRelease(cs);
  return im;
}
int main() {
  auto profile = loadProfile("profiles/macos14-settings.tsv");
  dlopen("/System/Library/Frameworks/Foundation.framework/Foundation", RTLD_NOW);
  id pool = msg(cls("NSAutoreleasePool"), "new");
  auto supplied = loadImage(fs::absolute("assets/sources/IOS_6_Settings_icon_iPad.webp"));
  auto suppliedBody = opaqueBounds(supplied);
  assert(CGRectEqualToRect(suppliedBody, CGRectMake(2, 2, 144, 144)));
  auto profileBytes = read("profiles/macos14-settings.tsv");
  std::string profileText(profileBytes.begin(), profileBytes.end());
  auto image = fixture(144, 144);
  auto body = opaqueBounds(image);
  assert(CGRectEqualToRect(body, CGRectMake(3, 4, 144, 144)));
  for (auto &[key, target] : profile) {
    auto [width, height, scale] = key;
    Header h{5,
             uint32_t(width * height * 4 * scale * scale),
             uint32_t(scale),
             float(width),
             float(height),
             0,
             0,
             float(width),
             float(height)};
    Bytes old(36 + h.length);
    memcpy(old.data(), &h, 36);
    auto result = repaint(old, image, &target, &body);
    assert(memcmp(old.data(), result.data(), 36) == 0);
    auto actual = measured(result, width * scale, height * scale);
    assert(CGRectEqualToRect(actual, target));
    auto suppliedResult = repaint(old, supplied, &target, &suppliedBody);
    // Its fully opaque body matches the stock icon edge rectangle at every size.
    // The original semi-transparent shadow is allowed to extend below that rectangle.
    assert(CGRectEqualToRect(measured(suppliedResult, width * scale, height * scale, 255), target));
    // Verify the tracked measurements against the original backups, when present.
    // The profile's hash identifies the original bytes independently of filenames.
    bool originalsPresent = fs::exists("backups/settings/original");
    if (originalsPresent) {
      bool matched = false;
      for (auto &entry : fs::directory_iterator("backups/settings/original")) {
        auto original = read(entry.path());
        auto oh = header(original);
        if (oh.width == width && oh.height == height && oh.scale == uint32_t(scale)) {
          assert(CGRectEqualToRect(measured(original, width * scale, height * scale), target));
          assert(profileText.find(hash(original)) != std::string::npos);
          matched = true;
        }
      }
      assert(matched);
    }
  }
  CGImageRelease(image);
  auto wide = fixture(144, 72);
  auto wb = opaqueBounds(wide);
  Header h{5, 256 * 256 * 4, 1, 256, 256, 0, 0, 256, 256};
  Bytes old(36 + h.length);
  memcpy(old.data(), &h, 36);
  auto target = targetBounds(h, profile);
  auto result = repaint(old, wide, &target, &wb);
  auto actual = measured(result, 256, 256);
  assert(actual.size.width == 206 && std::abs(actual.size.height - 103) <= 1);
  assert(std::abs(CGRectGetMidX(actual) - 128) < 1 && std::abs(CGRectGetMidY(actual) - 128) < 1);
  // Large remains unchanged: fit the entire source canvas, including authored padding.
  auto full = repaint(old, wide);
  assert(full != result);
  CGImageRelease(wide);
  bool rejected = false;
  h.width = 100;
  try {
    targetBounds(h, profile);
  } catch (const std::exception &) {
    rejected = true;
  }
  assert(rejected);
  CGImageRelease(supplied);
  msg<void>(pool, "drain");
  std::cout << "Sizing tests passed: all 14 measured rectangles, asymmetric padding, centering, "
               "aspect ratio, unknown-size refusal.\n";
}
