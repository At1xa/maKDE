#include "panel-image.hpp"
#include "panel-image.h"
#include "raster-cache.h"
#include "raster-policy.h"
#include "raster-stretch.h"
#include "../dock/frame.hpp"
#include <list>
#include <memory>
#include <mutex>
extern "C" void *objc_autoreleasePoolPush(void);
extern "C" void objc_autoreleasePoolPop(void *);
namespace menuPanel {
namespace {
constexpr size_t assetLimit = 4;
std::mutex lock;
mak4_raster_cache images{};
std::list<std::pair<std::string, std::shared_ptr<const oxygenPanel::Assets>>> assets;
struct Pool { void *p = objc_autoreleasePoolPush(); ~Pool() { objc_autoreleasePoolPop(p); } };
std::shared_ptr<const oxygenPanel::Assets> load(const std::string &directory, const std::string &side) {
  auto id = directory + '\n' + side;
  for (auto i = assets.begin(); i != assets.end(); ++i)
    if (i->first == id) { assets.splice(assets.end(), assets, i); return assets.back().second; }
  auto loaded = std::make_shared<oxygenPanel::Assets>(directory, side);
  if (assets.size() >= assetLimit) assets.pop_front();
  assets.emplace_back(id, loaded);
  return loaded;
}
std::string sideOf(const std::string &location) {
  need(location == "top" || location == "bottom", "Unsupported panel location: " + location);
  return location == "top" ? "north" : "south";
}
}

static CGImageRef cached(const std::string &directory, const std::string &location, unsigned borders, double width, double height, double scale, unsigned isMask, std::string &error) noexcept {
  try {
    need(!directory.empty(), "Missing Oxygen panel directory");
    std::string side = sideOf(location);
    borders &= oxygenPanel::AllBorders;
    mak4_raster_key key{directory.c_str(), unsigned(side == "south"), borders, unsigned(isMask), width, height, scale};
    std::shared_ptr<const oxygenPanel::Assets> loaded;
    {
      std::lock_guard<std::mutex> guard(lock);
      if (auto found = mak4_raster_get(&images, &key)) { error.clear(); return found; }
      Pool pool;
      loaded = load(directory, side);
    }
    Pool pool;
    auto rendered = isMask ? oxygenPanel::renderMask(*loaded, side, width, height, scale, borders)
                           : oxygenPanel::render(*loaded, side, width, height, scale, borders);
    need(rendered, "Cannot render Oxygen panel");
    if (isMask == 2) { auto compact = mak4_raster_stretch(rendered); CGImageRelease(rendered); rendered = compact; }
    {
      std::lock_guard<std::mutex> guard(lock);
      if (auto existing = mak4_raster_get(&images, &key)) {
        CGImageRelease(rendered);
        error.clear();
        return existing;
      }
      mak4_raster_put(&images, &key, rendered, MAK4_RASTER_BUDGET, MAK4_RASTER_ENTRIES);
    }
    error.clear();
    return rendered;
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
CGImageRef stretchMask(const std::string &directory, const std::string &location, unsigned borders, double width, double height, double scale, std::string &error) noexcept {
  return cached(directory, location, borders, width, height, scale, 2, error);
}

bool shadow(const std::string &directory, Shadow &out, std::string &error) noexcept {
  try {
    std::lock_guard<std::mutex> guard(lock);
    need(!directory.empty(), "Missing Oxygen panel directory");
    auto loaded = load(directory, "shadow");
    const char *names[8] = {"top", "topright", "right", "bottomright", "bottom", "bottomleft", "left", "topleft"};
    for (int i = 0; i < 8; i++) {
      auto &piece = loaded->at(std::string("shadow-") + names[i]);
      need(piece.image, "Unexpected solid shadow tile");
      out.tiles[i] = piece.image; out.sizes[i][0] = piece.w; out.sizes[i][1] = piece.h;
    }
    auto found = loaded->margins.find("shadow");
    need(found != loaded->margins.end(), "Oxygen panel manifest has no shadow margins; re-export assets");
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
    auto loaded = load(directory, side);
    auto found = loaded->margins.find(side);
    need(found != loaded->margins.end(), "Oxygen panel manifest has no margins for " + side + "; re-export assets");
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
  mak4_raster_clear(&images);
  assets.clear();
}

}

extern "C" void
mak4_panel_raster_use(struct mak4_raster_transition *transition,
                     CGImageRef image, int gap, int full_gap)
{
  std::lock_guard<std::mutex> guard(menuPanel::lock);
  mak4_raster_transition_use(&menuPanel::images, transition, image, gap, full_gap);
}

extern "C" void
mak4_panel_raster_settle(const struct mak4_raster_transition *transition)
{
  std::lock_guard<std::mutex> guard(menuPanel::lock);
  mak4_raster_transition_settle(&menuPanel::images, transition);
}

// The C interface (panel-image.h).
extern "C" __attribute__((visibility("hidden"))) int mak4_panel_margins(const char *directory, const char *location, double out[4]) {
    std::string error;
    return menuPanel::margins(directory, location, out, error);
}
extern "C" void mak4_panel_require(int condition, const char *reason) {
    need(condition, reason);
}
extern "C" void mak4_panel_checked_margins(const char *directory, const char *location, double out[4]) {
    std::string error;
    need(menuPanel::margins(directory, location, out, error), error);
}
extern "C" CGImageRef mak4_panel_image(const char *directory, const char *location, unsigned borders,
    double width, double height, double scale, char *error, size_t size) {
    std::string failure;
    auto image = menuPanel::image(directory, location, borders, width, height, scale, failure);
    if (size) snprintf(error, size, "%s", failure.c_str());
    return image;
}
extern "C" __attribute__((visibility("hidden"))) void mak4_panel_cache_clear(void) { menuPanel::clear(); }
// Cache-owned raster bytes and entries, for measurement probes.
extern "C" __attribute__((visibility("hidden"))) void mak4_panel_cache_usage(size_t *bytes, size_t *entries) {
    std::lock_guard<std::mutex> guard(menuPanel::lock);
    *bytes = menuPanel::images.bytes;
    *entries = menuPanel::images.count;
}
