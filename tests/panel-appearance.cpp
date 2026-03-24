// Plasma panel appearance targets: the Panel.qml opacity/floatingness state machine, the
// Kirigami animation curves and the floating padding. Pure logic, no AppKit.
#include "../src/menubar/panel-appearance.hpp"
#include <cstdio>
using namespace kdePanel;
static int failures = 0;
static void expect(bool ok, const char *what) {
    if (!ok) { printf("FAIL: %s\n", what); ++failures; }
}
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
    // OpacityMode: the setting names, the Adaptive default and a theme's veto.
    expect(opacityMode(nullptr) == OpacityMode::Adaptive, "the default opacity mode is Adaptive");
    expect(opacityMode("adaptive") == OpacityMode::Adaptive, "adaptive names Adaptive");
    expect(opacityMode("opaque") == OpacityMode::Opaque, "opaque names Opaque");
    expect(opacityMode("translucent") == OpacityMode::Translucent, "translucent names Translucent");
    expect(opacityMode("opaque", false) == OpacityMode::Translucent, "a theme without adaptive transparency vetoes to Translucent");

    // Docked, adaptive: the opacity follows a covering window, floatingness stays 0.
    Appearance a = appearance();
    State s = resolve(a);
    expect(!s.opaque && !s.floatPanel, "a docked uncovered adaptive panel is translucent");
    a.screenCovered = true;
    s = resolve(a);
    expect(s.opaque && s.opaqueApplets && !s.floatPanel, "a docked covered adaptive panel is opaque");
    // Docked, Opaque: always opaque, covered or not. Docked, Translucent: never opaque.
    expect(resolve(appearance(OpacityMode::Opaque)).opaque, "a docked opaque panel is opaque");
    expect(!resolve(appearance(OpacityMode::Translucent)).opaque, "a docked translucent panel is never opaque");
    a = appearance(OpacityMode::Translucent); a.screenCovered = true;
    expect(!resolve(a).opaque, "covering a translucent panel does not make it opaque");

    // Floating: uncovered translucent/adaptive float, uncovered opaque floats opaque, covered docks.
    a = appearance(); a.floating = true;
    s = resolve(a);
    expect(!s.opaque && s.floatPanel && s.floatingApplets, "an uncovered floating adaptive panel floats, translucent");
    a = appearance(OpacityMode::Opaque); a.floating = true;
    s = resolve(a);
    expect(s.opaque && s.opaqueApplets && s.floatPanel, "an uncovered floating opaque panel floats, opaque");
    a = appearance(OpacityMode::Translucent); a.floating = true;
    s = resolve(a);
    expect(!s.opaque && s.floatPanel, "an uncovered floating translucent panel floats, translucent");
    a = appearance(); a.floating = true; a.screenCovered = true;
    s = resolve(a);
    expect(s.opaque && !s.floatPanel, "a covered floating adaptive panel docks and turns opaque");
    a = appearance(OpacityMode::Translucent); a.floating = true; a.screenCovered = true;
    s = resolve(a);
    expect(!s.opaque && !s.floatPanel, "a covered floating translucent panel docks, still translucent");

    // floatingApplets: on when the panel floats, and also when the panel is docked but the user
    // asked for floating applets (Panel.qml:200/204, the && !floating term).
    a = appearance(); a.floating = true; a.floatingApplets = true;
    expect(resolve(a).floatingApplets, "a floating panel floats its applets");
    a = appearance(); a.floatingApplets = true;
    expect(resolve(a).floatingApplets, "a docked panel with floatingApplets set still floats them");
    a = appearance(OpacityMode::Opaque);
    expect(!resolve(a).floatingApplets, "the default docked panel does not float applets");

    // No compositing drops the opacity but keeps the floatingness (Panel.qml:215-218).
    a = appearance(OpacityMode::Opaque); a.compositing = false;
    State nc = resolve(a);
    expect(!nc.opaque && !nc.opaqueApplets && !nc.floatPanel, "without compositing the panel cannot be opaque");

    // The floating padding is the fixed padding scaled by floatingness, rounded; 8 px in Oxygen.
    expect(floatingPadding(fixedFloatingPadding, 0) == 0, "docked padding is gone");
    expect(floatingPadding(fixedFloatingPadding, 1) == 8, "settled floating padding is 8");
    expect(floatingPadding(fixedFloatingPadding, 0.5) == 4, "half floating is 4 px");
    expect(floatingPadding(fixedFloatingPadding, 0.4) == 3, "3.2 px rounds to 3");

    // The curves: panelOpacity is always OutCubic, floatingness is InCubic when docking.
    expect(near(opacityAt(0, 1, 0), 0) && near(opacityAt(0, 1, 1), 1), "opacity reaches both ends");
    expect(near(opacityAt(0, 1, 0.5), 0.875), "OutCubic is 0.875 at the midpoint");
    expect(near(opacityAt(1, 0, 0.5), 0.125), "OutCubic on the way back is still ease-out");
    expect(near(floatingnessAt(0, 1, 0.5), 0.875), "floating eases out");
    expect(near(floatingnessAt(1, 0, 0.5), 0.875), "docking eases in: 1 - 0.5^3 from the docked end");
    expect(near(floatingPadding(fixedFloatingPadding, floatingnessAt(0, 1, 0.5)), 7), "mid-float padding rounds 7");
    bool matched = true;
    for (double t = 0; t <= 1.0; t += 0.05) {
        matched = matched && near(opacityAt(0, 1, t), bezier(outCubicControl, t));
        matched = matched && near(floatingnessAt(1, 0, t), 1 - bezier(inCubicControl, t));
    }
    expect(matched, "the Core Animation control points are the same curves");
    expect(longDuration == 200 && shortDuration == 100, "Kirigami long/short durations are 200/100 ms");

    if (failures) { printf("%d failure(s)\n", failures); return 1; }
    puts("PASS: Plasma panel appearance (opacity/floatingness state machine, curves, padding)");
    return 0;
}
