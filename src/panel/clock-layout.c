#include <math.h>

#include "clock-layout.h"

/* Plasma 6.4.6 DigitalClock.qml compact geometry; keep fractional sizes. */
struct mak4_clock_metrics
mak4_clock_metrics_default(void)
{
	struct mak4_clock_metrics metrics = {
		24, 11, 13, 8, 4, 1024, 1, 1, 0, MAK4_CLOCK_ADAPTIVE
	};

	return metrics;
}

int
mak4_clock_one_line(const struct mak4_clock_metrics *m)
{
	if (m->display == MAK4_CLOCK_BESIDE)
		return 1;
	if (m->display == MAK4_CLOCK_BELOW)
		return 0;
	return m->horizontal && m->height <= 2 * m->smallFont &&
	    (m->showDate || m->timezoneVisible);
}

struct mak4_clock_fonts
mak4_clock_fonts(const struct mak4_clock_metrics *m)
{
	struct mak4_clock_fonts f = {0};

	if (mak4_clock_one_line(m)) {
		f.contentHeight = fmin(m->height, m->fontHelperHeight);
		f.timeHeight = f.dateHeight = f.contentHeight;
		f.timezoneHeight = 0.7 * f.contentHeight;
	} else {
		f.timeHeight = fmin(m->height *
		    ((m->showDate || m->timezoneVisible) ? 0.56 : 0.71),
		    3 * m->defaultFont);
		f.timezoneHeight = (m->showDate ? 0.7 : 0.8) * f.timeHeight;
		f.dateHeight = 0.8 * f.timeHeight;
		f.contentHeight = f.timeHeight +
		    ((m->showDate || m->timezoneVisible) ? f.dateHeight : 0);
	}
	f.time = f.timeHeight;
	f.timezone = f.timezoneHeight;
	f.date = f.dateHeight;
	return f;
}

struct mak4_clock_content
mak4_clock_content(const struct mak4_clock_metrics *m,
    const struct mak4_clock_fonts *f, const struct mak4_clock_widths *w,
    double space)
{
	struct mak4_clock_content c = {0};
	double zone;

	c.height = f->contentHeight;
	if (mak4_clock_one_line(m)) {
		c.separator = f->timeHeight / 16;
		c.width = w->time + (m->timezoneVisible ?
		    m->smallSpacing + w->timezone : 0) +
		    (m->showDate ? w->date + 2 * space + c.separator : 0);
	} else {
		zone = m->timezoneVisible ? w->timezone : 0;
		c.width = fmax(fmax(w->time + (m->showDate ? zone : 0),
		    zone), w->date) + m->largeSpacing;
	}
	return c;
}

struct mak4_clock_separator
mak4_clock_separator(double time_height, double content_height,
    double date_right, double space, int one_line, int show_date)
{
	struct mak4_clock_separator s;

	s.width = time_height / 16;
	s.height = time_height * 0.8;
	s.radius = s.width / 2;
	s.x = date_right + space + s.radius;
	s.y = (content_height - s.height) / 2;
	s.visible = one_line && show_date;
	return s;
}

int
mak4_clock_shows_seconds(int setting)
{
	return setting == 2;
}
