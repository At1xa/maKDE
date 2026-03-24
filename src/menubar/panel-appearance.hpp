// Plasma 6 panel appearance: which opacity and floatingness the panel background targets.
// plasma-desktop/desktoppackage/contents/views/Panel.qml 6.4.6 decides the target from the
// panel's opacity mode, its floating flag and whether a window covers it, and
// plasma-workspace/shell/panelview.cpp animates floatingness; the panelOpacity animation is
// Panel.qml's. Pure logic, no AppKit: the same answer is computed wherever the background is
// drawn, and the runtime drives the animation from these curves.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstring>
namespace kdePanel {
// PanelView::OpacityMode (plasma-workspace/shell/panelview.h:165-169). The "panelOpacity"
// entry holds this value in the panel's containment config (panelview.cpp:923 reads it with
// defaultOpacityMode(), :567 writes it); the default is Adaptive (panelview.cpp:178-181).
enum class OpacityMode { Adaptive = 0, Opaque = 1, Translucent = 2 };
// A Plasma theme can veto the mode: with [AdaptiveTransparency] disabled the getter reports
// Translucent whatever the setting is (panelview.cpp:544-550, Theme::adaptiveTransparencyEnabled
// theme.cpp:287-290). Oxygen enables it (oxygen/desktoptheme/oxygen/plasmarc), so the default
// Adaptive stays adaptive; the config uses the mode names rather than the enum ints.
inline OpacityMode opacityMode(const char *name, bool adaptiveTransparency=true) {
    if (!adaptiveTransparency) return OpacityMode::Translucent;
    if (name && !std::strcmp(name, "opaque")) return OpacityMode::Opaque;
    if (name && !std::strcmp(name, "translucent")) return OpacityMode::Translucent;
    return OpacityMode::Adaptive;
}
inline const char *opacityModeName(OpacityMode mode) {
    switch (mode) {
    case OpacityMode::Opaque: return "opaque";
    case OpacityMode::Translucent: return "translucent";
    default: return "adaptive";
    }
}
// The panel's inputs. floating is PanelView::setFloating (panelview.cpp:401-415); screenCovered
// is Panel.qml:191 (a touching window of a NormalPanel, see the window list helper); compositing
// is Panel.qml:190 and is always true on macOS; floatingApplets is containment.floatingApplets.
struct Appearance {
    OpacityMode mode = OpacityMode::Adaptive;
    bool floating = false;
    bool screenCovered = false;
    bool compositing = true;
    bool floatingApplets = false;
};
// What Panel.qml:193-232 assigns: opaque is panelOpacity's target (1 opaque, 0 translucent),
// floatPanel floatingnessTarget, and the two applet hints go to the containment.
struct State {
    bool opaque = false;
    bool floatPanel = false;
    bool opaqueApplets = false;
    bool floatingApplets = false;
};
// Panel.qml:196-214, four branches in order. Exactly one of isOpaque/isTransparent/isAdaptive
// holds (Panel.qml:186-188), so they are exhaustive; the last (Panel.qml:215-218) drops the
// opacity when the platform cannot composite, which macOS always can.
inline State resolve(const Appearance &a) {
    const bool floating = a.floating, covered = a.screenCovered;
    const bool isOpaque = a.mode == OpacityMode::Opaque;
    const bool isTransparent = a.mode == OpacityMode::Translucent;
    const bool isAdaptive = a.mode == OpacityMode::Adaptive;
    State s;
    if ((!floating || covered) && (isOpaque || (covered && isAdaptive))) {
        s.opaque = true; s.opaqueApplets = true; s.floatPanel = false;
        s.floatingApplets = a.floatingApplets && !floating;
    } else if ((!floating || covered) && (isTransparent || (!covered && isAdaptive))) {
        s.floatPanel = false; s.floatingApplets = a.floatingApplets && !floating;
    } else if ((floating && !covered) && (isTransparent || isAdaptive)) {
        s.floatPanel = true; s.floatingApplets = true;
    } else if (floating && !covered && isOpaque) {
        s.opaque = true; s.opaqueApplets = true; s.floatPanel = true; s.floatingApplets = true;
    }
    if (!a.compositing) { s.opaqueApplets = false; s.opaque = false; }
    return s;
}
// Panel.qml:46-57 and 54-57: the floating padding is the fixed padding times the animated
// floatingness, rounded, and 8 px when the theme has no "floating" prefix (Oxygen's
// floatingPanelSvg.usedPrefix is never "floating", so every side is 8).
constexpr int fixedFloatingPadding = 8;
inline int floatingPadding(int fixed, double floatingness) {
    return (int)std::lround(fixed * floatingness);
}
// Durations are Kirigami.Units (kirigami/src/platform/units.cpp: longDuration 200,
// shortDuration 100), read by Panel.qml:136 floatingnessAnimationDuration and by the
// panelOpacity NumberAnimation (Panel.qml:144).
constexpr int longDuration = 200;  // ms
constexpr int shortDuration = 100; // ms
// Animation curves. panelOpacity always eases OutCubic (Panel.qml:142-147); floatingness eases
// InCubic when it decreases, i.e. docking, and OutCubic when it increases, i.e. floating
// (panelview.cpp:1941-1947).
inline double easeOutCubic(double t) { t = std::clamp(t, 0.0, 1.0); return 1.0 - std::pow(1.0 - t, 3.0); }
inline double easeInCubic(double t) { t = std::clamp(t, 0.0, 1.0); return t * t * t; }
// The value between from and to at progress in [0,1], for panelOpacity and floatingness.
inline double opacityAt(double from, double to, double progress) {
    return from + (to - from) * easeOutCubic(progress);
}
inline double floatingnessAt(double from, double to, double progress) {
    return from + (to - from) * (from > to ? easeInCubic(progress) : easeOutCubic(progress));
}
// The same curves as Core Animation control points: a cubic Bezier with these points is exactly
// 1-(1-x)^3 and x^3, so the layers animate with Kirigami's curves. Used by the background.
constexpr double outCubicControl[4] = {1.0 / 3, 1, 2.0 / 3, 1};
constexpr double inCubicControl[4] = {1.0 / 3, 0, 2.0 / 3, 0};
}
