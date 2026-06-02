#include "panel-image.hpp"
#include "../dock/frame.hpp"
#include <list>
#include <memory>
#include <mutex>
#include <tuple>
extern "C" void *objc_autoreleasePoolPush(void);
extern "C" void objc_autoreleasePoolPop(void *);
namespace menuPanel {
namespace {
// Nine rounded floating poses, each with translucent/opaque artwork and a mask,
// at two display sizes/scales. Eight entries evicted poses during every transition.
constexpr size_t imageLimit = 64, assetLimit = 4;
using Key = std::tuple<std::string, std::string, unsigned, double, double, double, bool>; // ..., mask
struct Entry { Key key; CGImageRef image; };
std::mutex lock;
std::list<Entry> images; // most recently used last
std::list<std::pair<std::string, std::unique_ptr<oxygenPanel::Assets>>> assets;
struct Pool { void *p = objc_autoreleasePoolPush(); ~Pool() { objc_autoreleasePoolPop(p); } };
const oxygenPanel::Assets &load(const std::string &directory, const std::string &side) {
  auto id = directory + '\n' + side;
  for (auto i = assets.begin(); i != assets.end(); ++i)
    if (i->first == id) { assets.splice(assets.end(), assets, i); return *assets.back().second; }
  auto loaded = std::make_unique<oxygenPanel::Assets>(directory, side);
  if (assets.size() >= assetLimit) assets.pop_front();
  assets.emplace_back(id, std::move(loaded));
  return *assets.back().second;
}
std::string sideOf(const std::string &location) {
  need(location == "top" || location == "bottom", "Unsupported panel location: " + location);
  return location == "top" ? "north" : "south";
}
}

static CGImageRef cached(const std::string &directory, const std::string &location, unsigned borders, double width, double height, double scale, bool isMask, std::string &error) noexcept {
  try {
    std::lock_guard<std::mutex> guard(lock);
    need(!directory.empty(), "Missing Oxygen panel directory");
    std::string side = sideOf(location);
    borders &= oxygenPanel::AllBorders;
    Key key{directory, side, borders, width, height, scale, isMask};
    for (auto i = images.begin(); i != images.end(); ++i)
      if (i->key == key) { images.splice(images.end(), images, i); error.clear(); return CGImageRetain(images.back().image); }
    Pool pool;
    auto &assets = load(directory, side);
    auto rendered = isMask ? oxygenPanel::renderMask(assets, side, width, height, scale, borders)
                           : oxygenPanel::render(assets, side, width, height, scale, borders);
    need(rendered, "Cannot render Oxygen panel");
    if (images.size() >= imageLimit) { CGImageRelease(images.front().image); images.pop_front(); }
    images.push_back({key, rendered});
    error.clear();
    return CGImageRetain(rendered);
  } catch (const std::exception &e) {
    error = e.what();
  } catch (...) {
    error = "Unknown Oxygen panel failure";
  }
  return nullptr;
}

CGImageRef image(const std::string &directory, const std::string &location, unsigned borders, double width, double height, double scale, std::string &error) noexcept {
  return cached(directory, location, borders, width, height, scale, false, error);
}
CGImageRef mask(const std::string &directory, const std::string &location, unsigned borders, double width, double height, double scale, std::string &error) noexcept {
  return cached(directory, location, borders, width, height, scale, true, error);
}

bool shadow(const std::string &directory, Shadow &out, std::string &error) noexcept {
  try {
    std::lock_guard<std::mutex> guard(lock);
    need(!directory.empty(), "Missing Oxygen panel directory");
    auto &assets = load(directory, "shadow");
    const char *names[8] = {"top", "topright", "right", "bottomright", "bottom", "bottomleft", "left", "topleft"};
    for (int i = 0; i < 8; i++) {
      auto &piece = assets.at(std::string("shadow-") + names[i]);
      need(piece.image, "Unexpected solid shadow tile");
      out.tiles[i] = piece.image; out.sizes[i][0] = piece.w; out.sizes[i][1] = piece.h;
    }
    auto found = assets.margins.find("shadow");
    need(found != assets.margins.end(), "Oxygen panel manifest has no shadow margins; re-export assets");
    out.hints[0] = (int)std::lround(found->second.left); out.hints[1] = (int)std::lround(found->second.top);
    out.hints[2] = (int)std::lround(found->second.right); out.hints[3] = (int)std::lround(found->second.bottom);
    error.clear();
    return true;
  } catch (const std::exception &e) {
    error = e.what();
  } catch (...) {
    error = "Unknown Oxygen panel failure";
  }
  return false;
}

bool margins(const std::string &directory, const std::string &location, double out[4], std::string &error) noexcept {
  try {
    std::lock_guard<std::mutex> guard(lock);
    need(!directory.empty(), "Missing Oxygen panel directory");
    std::string side = sideOf(location);
    auto &assets = load(directory, side);
    auto found = assets.margins.find(side);
    need(found != assets.margins.end(), "Oxygen panel manifest has no margins for " + side + "; re-export assets");
    out[0] = found->second.left; out[1] = found->second.top; out[2] = found->second.right; out[3] = found->second.bottom;
    error.clear();
    return true;
  } catch (const std::exception &e) {
    error = e.what();
  } catch (...) {
    error = "Unknown Oxygen panel failure";
  }
  return false;
}

void clear() noexcept {
  std::lock_guard<std::mutex> guard(lock);
  for (auto &e : images) CGImageRelease(e.image);
  images.clear();
  assets.clear();
}
}
