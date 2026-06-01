// Digital Clock applet compact layout without a display (DigitalClock.qml states and
// config/main.xml defaults, plasma-workspace 6.4.6).
#include "../src/menubar/clock.hpp"
#include "../src/panel/DigitalClock.hpp"
#include <cstdio>
using namespace kdeClock;
static int failures = 0;
static void expect(bool ok, const char *what) { if (!ok) { printf("FAIL: %s\n", what); ++failures; } }
static bool near(double a, double b) { return std::fabs(a - b) < 1e-9; }
int main() {
  // One-line vs two-line: Adaptive is height <= 2 x small font on a horizontal panel.
  Metrics m;
  expect(!oneLine(m), "24 px with an 11 px small font leaves the adaptive clock two lines");
  m.height = 22;
  expect(oneLine(m), "22 px is exactly two small-font lines");
  m.height = 24; m.display = DateDisplay::BesideTime;
  expect(oneLine(m), "BesideTime is always one line");
  m.display = DateDisplay::BelowTime;
  expect(!oneLine(m), "BelowTime is never one line");
  m.display = DateDisplay::Adaptive; m.showDate = false;
  expect(!oneLine(m), "adaptive without a date or time zone has nothing to place beside the time");
  m.showDate = true; m.horizontal = false;
  expect(!oneLine(m), "a vertical panel is never one line");
  m.horizontal = true;

  // Two-line sizes: 0.56 of the height with a date, capped at 3 x the default font.
  Fonts f = fonts(m);
  expect(near(f.timeHeight, 24 * 0.56) && near(f.time, 24 * 0.56), "time label takes 0.56 of the panel height");
  expect(near(f.dateHeight, 0.8 * f.timeHeight) && near(f.date, f.dateHeight), "the date is 0.8 of the time label");
  expect(near(f.contentHeight, f.timeHeight + 0.8 * f.timeHeight), "two stacked lines make the content height");

  // The cap: a tall panel stops at 3 x the default font (autoFontAndSize).
  m.height = 80;
  f = fonts(m);
  expect(near(f.timeHeight, 3 * m.defaultFont), "the time font stops at 3 x the default font");
  // Without a date the single line uses 0.71.
  m = {}; m.showDate = false; m.height = 44;
  f = fonts(m);
  expect(near(f.timeHeight, 44 * 0.71), "without a date the time uses 0.71 of the panel height");
  expect(near(f.contentHeight, f.timeHeight), "a time-only clock is one line tall");

  // One-line sizes: the labels fill the applet height, the zone is 0.7 of it.
  m = {}; m.height = 22;
  f = fonts(m);
  expect(near(f.timeHeight, 22) && near(f.dateHeight, 22) && near(f.contentHeight, 22), "one line fills the height");
  expect(near(f.timezoneHeight, 0.7 * 22), "the time zone is 0.7 of the one-line height");

  // One-line content: date + two spaces + separator + the time grid.
  Widths w{60, 20, 40};
  Content c = content(m, f, w, 3);
  expect(near(c.separator, 22.0 / 16) && near(c.width, 40 + 2 * 3 + 22.0 / 16 + 60), "one-line content width");
  expect(near(c.height, 22), "one-line content height");
  // Two-line content: the wider line plus largeSpacing.
  m.height = 24;
  f = fonts(m);
  c = content(m, f, w, 3);
  expect(near(c.width, std::max(60.0, 40.0) + 8), "two-line content is the wider line plus largeSpacing");
  // A visible time zone joins the grid in one line and the first line in two.
  m.height = 22; f = fonts(m);
  Metrics z = m; z.timezoneVisible = true;
  Content cz = content(z, fonts(z), w, 3);
  expect(near(cz.width, 40 + 2 * 3 + 22.0 / 16 + 60 + 4 + 20), "a visible zone adds smallSpacing and its width");
  expect(showsSeconds(2) && !showsSeconds(1) && !showsSeconds(0), "only 'Always' shows seconds");

  // DigitalClock.qml:574-580: fractional capsule between date and time.
  const auto s = separatorGeometry(22, 22, 40, 3, true, true);
  expect(s.visible && near(s.width, 1.375) && near(s.height, 17.6), "separator uses the time label dimensions");
  expect(near(s.radius, 0.6875), "separator has semicircular ends");
  expect(near(s.x, 43.6875) && near(s.y, 2.2), "separator preserves fractional left margin and vertical centring");
  expect(!separatorGeometry(22,22,40,3,false,true).visible, "stacked clock hides separator");
  expect(!separatorGeometry(22,22,0,3,true,false).visible, "date-free clock hides separator");
  const auto shortHelper = separatorGeometry(12, 12, 21.5, 2.25, true, true);
  expect(near(shortHelper.x,24.125) && near(shortHelper.y,1.2) && near(shortHelper.radius,0.375), "separator follows fitted label height and measured space");

  if (failures) { printf("%d failure(s)\n", failures); return 1; }
  puts("PASS: Digital Clock compact layout and separator geometry (25 checks)");
  return 0;
}
