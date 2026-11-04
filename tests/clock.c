#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "../src/panel/clock-layout.h"

#define CHECK(e) do { \
        if (!(e)) { \
                fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #e); \
                exit(1); \
        } \
} while (0)

static int
near(double a, double b)
{
	return fabs(a - b) < 1e-9;
}

static struct mak4_clock_content
measure(struct mak4_clock_metrics m, const struct mak4_clock_widths *w)
{
	struct mak4_clock_fonts f = mak4_clock_fonts(&m);

	return mak4_clock_content(&m, &f, w, 3);
}

int
main(void)
{
	struct mak4_clock_metrics m = mak4_clock_metrics_default(), z;
	struct mak4_clock_fonts f;
	struct mak4_clock_widths w = {60, 20, 40};
	struct mak4_clock_content c;
	struct mak4_clock_separator s;
	double separator = 22.0 / 16;

	/* Adaptive mode changes at twice the small font height. */
	CHECK(!mak4_clock_one_line(&m));
	m.height = 22;
	CHECK(mak4_clock_one_line(&m));
	m.height = 24;
	m.display = MAK4_CLOCK_BESIDE;
	CHECK(mak4_clock_one_line(&m));
	m.display = MAK4_CLOCK_BELOW;
	CHECK(!mak4_clock_one_line(&m));
	m.display = MAK4_CLOCK_ADAPTIVE;
	m.showDate = 0;
	CHECK(!mak4_clock_one_line(&m));

	m = mak4_clock_metrics_default();
	f = mak4_clock_fonts(&m);
	CHECK(near(f.timeHeight, 24 * 0.56) && near(f.time, f.timeHeight));
	CHECK(near(f.dateHeight, 0.8 * f.timeHeight) &&
	    near(f.date, f.dateHeight));
	CHECK(near(f.contentHeight, 1.8 * f.timeHeight));
	m.height = 80;
	CHECK(near(mak4_clock_fonts(&m).timeHeight, 3 * m.defaultFont));
	m = mak4_clock_metrics_default();
	m.showDate = 0;
	m.height = 44;
	f = mak4_clock_fonts(&m);
	CHECK(near(f.timeHeight, 44 * 0.71) &&
	    near(f.contentHeight, f.timeHeight));
	m = mak4_clock_metrics_default();
	m.height = 22;
	f = mak4_clock_fonts(&m);
	CHECK(near(f.timeHeight, 22) && near(f.dateHeight, 22) &&
	    near(f.contentHeight, 22));
	CHECK(near(f.timezoneHeight, 0.7 * 22));

	c = measure(m, &w);
	CHECK(near(c.separator, separator) &&
	    near(c.width, 40 + 2 * 3 + separator + 60));
	CHECK(near(c.height, 22));
	z = m;
	z.timezoneVisible = 1;
	CHECK(near(measure(z, &w).width,
	    40 + 2 * 3 + separator + 60 + 4 + 20));
	m.height = 24;
	CHECK(near(measure(m, &w).width, 60 + 8));
	CHECK(mak4_clock_shows_seconds(2) && !mak4_clock_shows_seconds(1) &&
	    !mak4_clock_shows_seconds(0));

	/* DigitalClock.qml keeps fractional separator geometry. */
	s = mak4_clock_separator(22, 22, 40, 3, 1, 1);
	CHECK(s.visible && near(s.width, 22.0 / 16) &&
	    near(s.height, 0.8 * 22));
	CHECK(near(s.radius, s.width / 2));
	CHECK(near(s.x, 40 + 3 + s.radius) && near(s.y, (22 - s.height) / 2));
	CHECK(!mak4_clock_separator(22, 22, 40, 3, 0, 1).visible);
	CHECK(!mak4_clock_separator(22, 22, 0, 3, 1, 0).visible);
	s = mak4_clock_separator(12, 12, 21.5, 2.25, 1, 1);
	CHECK(near(s.x, 21.5 + 2.25 + 0.375) && near(s.y, 1.2) &&
	    near(s.radius, 0.375));
	puts("PASS: C clock modes, font sizes, content widths and separators");
	return 0;
}
