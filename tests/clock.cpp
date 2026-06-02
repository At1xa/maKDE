// KDE Digital Clock compact layout (DigitalClock.qml and config/main.xml defaults,
// plasma-workspace 6.4.6). Pure arithmetic, no display.
#include "../src/menubar/clock.hpp"
#include "../src/panel/DigitalClock.hpp"
#include "check.hpp"
#include <cmath>

using namespace kdeClock;

static bool near(double a, double b) { return std::fabs(a - b) < 1e-9; }

static void lines() {
    check::section("One line or two (Adaptive: height <= 2 x the 11 pt small font)");
    Metrics m;
    check::that(!oneLine(m), "24 pt: two lines");
    m.height = 22;
    check::that(oneLine(m), "22 pt: exactly two small-font lines, so one line");
    m.height = 24;
    m.display = DateDisplay::BesideTime;
    check::that(oneLine(m), "BesideTime is always one line");
    m.display = DateDisplay::BelowTime;
    check::that(!oneLine(m), "BelowTime is never one line");
    m.display = DateDisplay::Adaptive;
    m.showDate = false;
    check::that(!oneLine(m), "Adaptive without a date has nothing to put beside the time");
}

static void fontSizes() {
    check::section("Font sizes");
    Metrics m;
    Fonts f = fonts(m);
    check::that(near(f.timeHeight, 24 * 0.56) && near(f.time, f.timeHeight), "two lines with a date: time is 0.56 x height");
    check::that(near(f.dateHeight, 0.8 * f.timeHeight) && near(f.date, f.dateHeight), "the date is 0.8 x the time");
    check::that(near(f.contentHeight, 1.8 * f.timeHeight), "content height is time + date");
    m.height = 80;
    check::that(near(fonts(m).timeHeight, 3 * m.defaultFont), "a tall panel caps the time at 3 x the default font");
    m = {};
    m.showDate = false;
    m.height = 44;
    f = fonts(m);
    check::that(near(f.timeHeight, 44 * 0.71) && near(f.contentHeight, f.timeHeight), "time only: one line at 0.71 x height");
    m = {};
    m.height = 22;
    f = fonts(m);
    check::that(near(f.timeHeight, 22) && near(f.dateHeight, 22) && near(f.contentHeight, 22), "one line: labels fill the height");
    check::that(near(f.timezoneHeight, 0.7 * 22), "one line: the time zone is 0.7 x height");
}

static void contentWidth() {
    check::section("Content width (date 60, zone 20, time 40, spacing 3)");
    Widths w{60, 20, 40};
    Metrics m;
    m.height = 22;
    Content c = content(m, fonts(m), w, 3);
    double separator = 22.0 / 16;
    check::that(near(c.separator, separator) && near(c.width, 40 + 2 * 3 + separator + 60), "one line: time + two spaces + separator + date");
    check::that(near(c.height, 22), "one line: content height is the panel height");
    Metrics z = m;
    z.timezoneVisible = true;
    check::that(near(content(z, fonts(z), w, 3).width, 40 + 2 * 3 + separator + 60 + 4 + 20), "a visible zone adds smallSpacing + its width");
    m.height = 24;
    check::that(near(content(m, fonts(m), w, 3).width, 60 + 8), "two lines: the wider line + largeSpacing");
    check::that(showsSeconds(2) && !showsSeconds(1) && !showsSeconds(0), "only 'Always' (2) shows seconds");
}

static void separator() {
    check::section("Separator capsule (DigitalClock.qml:574-580)");
    auto s = separatorGeometry(22, 22, 40, 3, true, true);
    check::that(s.visible && near(s.width, 22.0 / 16) && near(s.height, 0.8 * 22), "width height/16, height 0.8 x the time label");
    check::that(near(s.radius, s.width / 2), "radius is half the width: semicircular ends");
    check::that(near(s.x, 40 + 3 + s.radius) && near(s.y, (22 - s.height) / 2), "x keeps its fraction; y is centred");
    check::that(!separatorGeometry(22, 22, 40, 3, false, true).visible, "hidden when the clock is stacked");
    check::that(!separatorGeometry(22, 22, 0, 3, true, false).visible, "hidden without a date");
    auto small = separatorGeometry(12, 12, 21.5, 2.25, true, true);
    check::that(near(small.x, 21.5 + 2.25 + 0.375) && near(small.y, 1.2) && near(small.radius, 0.375), "follows a 12 pt label and fractional spacing");
}

int main() {
    lines();
    fontSizes();
    contentWidth();
    separator();
    return check::finish("Digital Clock");
}
