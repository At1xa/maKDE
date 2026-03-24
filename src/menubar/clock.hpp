// Plasma 6 Digital Clock applet compact representation, for a horizontal panel.
// plasma-workspace/applets/digital-clock 6.4.6: layout and font sizing are the
// DigitalClock.qml states, the enabled features are config/main.xml defaults.
// The compact representation never shows seconds (they are the tooltip's, showSeconds 1).
// Font metrics are the platform's (Qt's default/small font have no macOS equivalent).
// Pure logic, no AppKit: the same answer is computed wherever the clock is drawn.
#pragma once
#include <algorithm>
#include <cmath>
namespace kdeClock {
// Settings::dateDisplayFormat (config/main.xml:106-114). 0 Adaptive, 1 BesideTime, 2 BelowTime.
enum class DateDisplay { Adaptive = 0, BesideTime = 1, BelowTime = 2 };
// The applet's inputs. height is Plasmoid height, i.e. the panel content height in points.
// smallFont/defaultFont are Kirigami.Theme fonts' pixel sizes (Qt pixels). largeSpacing is
// Kirigami.Units.largeSpacing. fontHelperHeight approximates fontHelper.contentHeight
// (DigitalClock.qml:306): a VerticalFit label at a 1024 px box, always >= the panel height.
struct Metrics {
  double height = 24;
  double smallFont = 11;
  double defaultFont = 13;
  double largeSpacing = 8;
  double smallSpacing = 4;
  double fontHelperHeight = 1024;
  bool horizontal = true;
  bool showDate = true;        // config main.xml:22-25, default true
  bool timezoneVisible = false; // showLocalTimezone false (main.xml:9-12) with the Local zone
  DateDisplay display = DateDisplay::Adaptive; // main.xml:106-114, default Adaptive
};
// oneLineMode (DigitalClock.qml:61-74): BesideTime always, BelowTime never, otherwise
// Adaptive on a horizontal panel when the applet fits two small-font lines and there is
// something to put beside the time.
inline bool oneLine(const Metrics &m) {
  if (m.display == DateDisplay::BesideTime) return true;
  if (m.display == DateDisplay::BelowTime) return false;
  return m.horizontal && m.height <= 2 * m.smallFont && (m.showDate || m.timezoneVisible);
}
// Pixel sizes and label heights, from the horizontalPanel (two-line) and oneLineDate states.
struct Fonts {
  double time = 0, timeHeight = 0;
  double timezone = 0, timezoneHeight = 0;
  double date = 0, dateHeight = 0;
  double contentHeight = 0;
};
inline Fonts fonts(const Metrics &m) {
  Fonts f;
  if (oneLine(m)) {
    // DigitalClock.qml:306: sizehelper.height = min(main.height, fontHelper.contentHeight),
    // and every label is that tall (timeLabel/dateLabel VerticalFit, 290/306).
    f.contentHeight = std::min(m.height, m.fontHelperHeight);
    f.timeHeight = f.dateHeight = f.contentHeight;
    f.timezoneHeight = 0.7 * f.contentHeight; // DigitalClock.qml:296
  } else {
    // DigitalClock.qml:227-228: 0.56 with a date or time zone, else 0.71, capped at
    // fontHelper.font.pixelSize (autoFontAndSize: 3 x Kirigami default, 627).
    const double cap = 3 * m.defaultFont;
    f.timeHeight = std::min((m.showDate || m.timezoneVisible) ? m.height * 0.56 : m.height * 0.71, cap);
    f.timezoneHeight = m.showDate ? 0.7 * f.timeHeight : 0.8 * f.timeHeight; // DigitalClock.qml:194
    f.dateHeight = 0.8 * f.timeHeight;                                       // DigitalClock.qml:203
    // DigitalClock.qml:165: the grid plus 0.8 of a line when the date or zone is shown.
    f.contentHeight = f.timeHeight + ((m.showDate || m.timezoneVisible) ? 0.8 * f.timeHeight : 0);
  }
  // Time and time zone labels take their height as pixel size (188, 197); the date too (207).
  f.time = f.timeHeight;
  f.timezone = f.timezoneHeight;
  f.date = f.dateHeight;
  return f;
}
// Painted widths of the time, time zone and date strings at the sizes above.
struct Widths { double time = 0; double timezone = 0; double date = 0; };
// spaceAdvance: timeMetrics.advanceWidth(" ") at the date's size (DigitalClock.qml:578).
// Returns the compact representation's content size, which the panel lays out as one applet.
struct Content { double width = 0; double height = 0; double separator = 0; };
inline Content content(const Metrics &m, const Fonts &f, const Widths &w, double spaceAdvance) {
  Content c;
  c.height = f.contentHeight;
  if (oneLine(m)) {
    // DigitalClock.qml:252: the date, two spaces and a separator, then the grid. The grid is
    // the time label plus smallSpacing and the time zone label when it is visible (532, 565).
    const double separator = f.timeHeight / 16; // DigitalClock.qml:574
    const double grid = w.time + (m.timezoneVisible ? m.smallSpacing + w.timezone : 0);
    c.width = (m.showDate ? w.date + 2 * spaceAdvance + separator : 0) + grid;
    c.separator = separator;
  } else {
    // DigitalClock.qml:166-167: the wider of the two stacked lines plus largeSpacing. A hidden
    // time zone label has an empty text, so its painted width is zero (722, 561).
    const double tz = m.timezoneVisible ? w.timezone : 0;
    c.width = std::max({w.time + (m.showDate ? tz : 0), tz, w.date}) + m.largeSpacing;
  }
  return c;
}
// The compact representation shows seconds only when the setting is "Always"
// (showSeconds 2, DigitalClock.qml:546); the default 1 is the tooltip's.
inline bool showsSeconds(int showSeconds) { return showSeconds == 2; }
} // namespace kdeClock
