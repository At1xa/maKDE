#ifndef MAK4_CLOCK_LAYOUT_H
#define MAK4_CLOCK_LAYOUT_H

enum {
	MAK4_CLOCK_ADAPTIVE,
	MAK4_CLOCK_BESIDE,
	MAK4_CLOCK_BELOW
};

struct mak4_clock_metrics {
	double height, smallFont, defaultFont, largeSpacing, smallSpacing;
	double fontHelperHeight;
	int horizontal, showDate, timezoneVisible, display;
};
struct mak4_clock_fonts {
	double time, timeHeight, timezone, timezoneHeight, date, dateHeight;
	double contentHeight;
};
struct mak4_clock_widths { double time, timezone, date; };
struct mak4_clock_content { double width, height, separator; };
struct mak4_clock_separator {
	double x, y, width, height, radius;
	int visible;
};

#ifdef __cplusplus
extern "C" {
#endif
struct mak4_clock_metrics mak4_clock_metrics_default(void);
int mak4_clock_one_line(const struct mak4_clock_metrics *metrics);
struct mak4_clock_fonts mak4_clock_fonts(
    const struct mak4_clock_metrics *metrics);
struct mak4_clock_content mak4_clock_content(
    const struct mak4_clock_metrics *metrics,
    const struct mak4_clock_fonts *fonts,
    const struct mak4_clock_widths *widths, double space);
struct mak4_clock_separator mak4_clock_separator(double time_height,
    double content_height, double date_right, double space,
    int one_line, int show_date);
int mak4_clock_shows_seconds(int setting);
#ifdef __cplusplus
}
#endif
#endif
