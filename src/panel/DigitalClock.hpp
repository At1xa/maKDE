// Horizontal compact DigitalClock.qml geometry, Plasma 6.4.6.
// Source: $MAK4_RESEARCH/local/kde/plasma-workspace/applets/digital-clock/package/
// contents/ui/DigitalClock.qml:569-582. Coordinates are relative to contentItem,
// with y down as in QML. Keep fractional values until the drawing boundary.
#pragma once
namespace kdeClock {
struct Separator {
    double x = 0, y = 0, width = 0, height = 0, radius = 0;
    bool visible = false;
};
inline Separator separatorGeometry(double timeHeight, double contentHeight,
                                   double dateRight, double spaceAdvance,
                                   bool oneLine, bool showDate) {
    Separator s;
    s.width = timeHeight / 16;
    s.height = timeHeight * 0.8;
    s.radius = s.width / 2;
    s.x = dateRight + spaceAdvance + s.width / 2;
    s.y = (contentHeight - s.height) / 2;
    s.visible = oneLine && showDate;
    return s;
}
} // namespace kdeClock
