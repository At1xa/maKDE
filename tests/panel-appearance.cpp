// Plasma panel appearance targets: the Panel.qml opacity/floatingness state machine, the
// Kirigami animation curves and the floating padding. Pure logic, no AppKit.
#include "../src/menubar/panel-appearance.hpp"
#include "check.hpp"
#include <cmath>
using namespace kdePanel;
static bool near(double a, double b) { return std::fabs(a - b) < 1e-9; }
// An appearance with everything true by default, so each check names only what it changes.
static Appearance appearance(OpacityMode mode = OpacityMode::Adaptive) {
    Appearance a;
    a.mode = mode;
    return a;
}
// The cubic Bezier Panel.qml's easing names stand for, evaluated at parameter = x (both control
// points' x are 1/3 and 2/3, so the parameter is the x coordinate).
static double bezier(const double c[4], double t) {
    const double u = 1 - t;
    return 3 * u * u * t * c[1] + 3 * u * t * t * c[3] + t * t * t;
}
int main() {
    check::section("Opacity mode setting");
    // OpacityMode: the setting names, the Adaptive default and a theme's veto.
    check::that(opacityMode(nullptr) == OpacityMode::Adaptive, "the default opacity mode is Adaptive");
    check::that(opacityMode("adaptive") == OpacityMode::Adaptive, "adaptive names Adaptive");
    check::that(opacityMode("opaque") == OpacityMode::Opaque, "opaque names Opaque");
    check::that(opacityMode("translucent") == OpacityMode::Translucent, "translucent names Translucent");
    check::that(opacityMode("opaque", false) == OpacityMode::Translucent, "a theme without adaptive transparency vetoes to Translucent");

    check::section("Docked");
    // Docked, adaptive: the opacity follows a covering window, floatingness stays 0.
    Appearance a = appearance();
    State s = resolve(a);
    check::that(!s.opaque && !s.floatPanel, "a docked uncovered adaptive panel is translucent");
    a.screenCovered = true;
    s = resolve(a);
    check::that(s.opaque && s.opaqueApplets && !s.floatPanel, "a docked covered adaptive panel is opaque");
    // Docked, Opaque: always opaque, covered or not. Docked, Translucent: never opaque.
    check::that(resolve(appearance(OpacityMode::Opaque)).opaque, "a docked opaque panel is opaque");
    check::that(!resolve(appearance(OpacityMode::Translucent)).opaque, "a docked translucent panel is never opaque");
    a = appearance(OpacityMode::Translucent); a.screenCovered = true;
    check::that(!resolve(a).opaque, "covering a translucent panel does not make it opaque");

    check::section("Floating");
    // Floating: uncovered translucent/adaptive float, uncovered opaque floats opaque, covered docks.
    a = appearance(); a.floating = true;
    s = resolve(a);
    check::that(!s.opaque && s.floatPanel && s.floatingApplets, "an uncovered floating adaptive panel floats, translucent");
    a = appearance(OpacityMode::Opaque); a.floating = true;
    s = resolve(a);
    check::that(s.opaque && s.opaqueApplets && s.floatPanel, "an uncovered floating opaque panel floats, opaque");
    a = appearance(OpacityMode::Translucent); a.floating = true;
    s = resolve(a);
    check::that(!s.opaque && s.floatPanel, "an uncovered floating translucent panel floats, translucent");
    a = appearance(); a.floating = true; a.screenCovered = true;
    s = resolve(a);
    check::that(s.opaque && !s.floatPanel, "a covered floating adaptive panel docks and turns opaque");
    a = appearance(OpacityMode::Translucent); a.floating = true; a.screenCovered = true;
    s = resolve(a);
    check::that(!s.opaque && !s.floatPanel, "a covered floating translucent panel docks, still translucent");

    // floatingApplets: on when the panel floats, and also when the panel is docked but the user
    // asked for floating applets (Panel.qml:200/204, the && !floating term).
    a = appearance(); a.floating = true; a.floatingApplets = true;
    check::that(resolve(a).floatingApplets, "a floating panel floats its applets");
    a = appearance(); a.floatingApplets = true;
    check::that(resolve(a).floatingApplets, "a docked panel with floatingApplets set still floats them");
    a = appearance(OpacityMode::Opaque);
    check::that(!resolve(a).floatingApplets, "the default docked panel does not float applets");

    // No compositing drops the opacity but keeps the floatingness (Panel.qml:215-218).
    a = appearance(OpacityMode::Opaque); a.compositing = false;
    State nc = resolve(a);
    check::that(!nc.opaque && !nc.opaqueApplets && !nc.floatPanel, "without compositing the panel cannot be opaque");

    check::section("Padding and curves");
    // The floating padding is the fixed padding scaled by floatingness, rounded; 8 px in Oxygen.
    check::that(floatingPadding(fixedFloatingPadding, 0) == 0, "docked padding is gone");
    check::that(floatingPadding(fixedFloatingPadding, 1) == 8, "settled floating padding is 8");
    check::that(floatingPadding(fixedFloatingPadding, 0.5) == 4, "half floating is 4 px");
    check::that(floatingPadding(fixedFloatingPadding, 0.4) == 3, "3.2 px rounds to 3");

    // The curves: panelOpacity is always OutCubic, floatingness is InCubic when docking.
    check::that(near(opacityAt(0, 1, 0), 0) && near(opacityAt(0, 1, 1), 1), "opacity reaches both ends");
    check::that(near(opacityAt(0, 1, 0.5), 0.875), "OutCubic is 0.875 at the midpoint");
    check::that(near(opacityAt(1, 0, 0.5), 0.125), "OutCubic on the way back is still ease-out");
    check::that(near(floatingnessAt(0, 1, 0.5), 0.875), "floating eases out");
    check::that(near(floatingnessAt(1, 0, 0.5), 0.875), "docking eases in: 1 - 0.5^3 from the docked end");
    check::that(near(floatingPadding(fixedFloatingPadding, floatingnessAt(0, 1, 0.5)), 7), "mid-float padding rounds 7");
    bool matched = true;
    for (double t = 0; t <= 1.0; t += 0.05) {
        matched = matched && near(opacityAt(0, 1, t), bezier(outCubicControl, t));
        matched = matched && near(floatingnessAt(1, 0, t), 1 - bezier(inCubicControl, t));
    }
    check::that(matched, "the Core Animation control points are the same curves");
    check::that(longDuration == 200 && shortDuration == 100, "Kirigami long/short durations are 200/100 ms");

    return check::finish("Panel appearance");
}
