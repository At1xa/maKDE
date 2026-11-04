#pragma once
#include <CoreGraphics/CoreGraphics.h>
#include <string>
// Oxygen panel background for replacement menu bar surfaces, rendered from the
// assets/oxygen-panel layout by the shared Dock frame renderer.
namespace menuPanel {
// location: "top" (north artwork) or "bottom" (south artwork). borders: MAK4_PANEL_* border flags,
// as PanelView::updateEnabledBorders() computes them. Returns a retained image (caller
// releases) and clears error, or nullptr with error set. Identical requests return the same
// immutable image while it stays cached.
__attribute__((visibility("hidden"))) CGImageRef image(const std::string &directory, const std::string &location, unsigned borders, double width, double height, double scale, std::string &error) noexcept;
// KSvg fixed margins of the location's frame (left, top, right, bottom); false with error set.
__attribute__((visibility("hidden"))) bool margins(const std::string &directory, const std::string &location, double out[4], std::string &error) noexcept;
// The frame's mask (alpha only matters) for the same request; cached like image().
__attribute__((visibility("hidden"))) CGImageRef mask(const std::string &directory, const std::string &location, unsigned borders, double width, double height, double scale, std::string &error) noexcept;
// A losslessly compacted mask for the resizable NSVisualEffectView consumer.
__attribute__((visibility("hidden"))) CGImageRef stretchMask(const std::string &directory, const std::string &location, unsigned borders, double width, double height, double scale, std::string &error) noexcept;
// KWin panel shadow tiles in PanelShadows order (top, topright, right, bottomright, bottom,
// bottomleft, left, topleft): images stay owned by the cache until clear(); sizes in points;
// hints: shadow-hint-{left,top,right,bottom}-margin. False with error set.
struct Shadow { CGImageRef tiles[8]; double sizes[8][2]; int hints[4]; };
__attribute__((visibility("hidden"))) bool shadow(const std::string &directory, Shadow &out, std::string &error) noexcept;
// Releases cached images and decoded assets; images held by callers stay valid.
__attribute__((visibility("hidden"))) void clear() noexcept;
// Cache-owned raster bytes and entries, followed by hits, misses and evictions.
__attribute__((visibility("hidden"))) void cacheUsage(size_t out[5]) noexcept;
}
