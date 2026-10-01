#include <CoreGraphics/CoreGraphics.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/panel/task-theme.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); \
    exit(1); \
} } while (0)

struct fixture { unsigned queries, metrics, renders; int fail; };

static int
exists(void *context, const char *prefix)
{
	struct fixture *fixture = context;

	++fixture->queries;
	return !strcmp(prefix, "normal") || !strcmp(prefix, "focus") ||
	    !strcmp(prefix, "north-normal") ||
	    !strcmp(prefix, "north-focus") || !strcmp(prefix, "north-hover");
}

static int
margins(void *context, const char *prefix, struct mak4_task_margins *out)
{
	struct fixture *fixture = context;

	(void)prefix;
	++fixture->metrics;
	*out = (struct mak4_task_margins){2, 6, 2, 6};
	return 1;
}

static CGImageRef
render(void *context, const char *prefix, double width, double height,
    double scale)
{
	struct fixture *fixture = context;
	CGContextRef bitmap;
	CGImageRef image;
	size_t w = lround(width * scale), h = lround(height * scale);

	(void)prefix;
	++fixture->renders;
	if (fixture->fail)
		return NULL;
	bitmap = CGBitmapContextCreate(NULL, w, h, 8, w, NULL,
	    kCGImageAlphaOnly);
	CHECK(bitmap);
	image = CGBitmapContextCreateImage(bitmap);
	CGContextRelease(bitmap);
	return image;
}

int
main(void)
{
	struct fixture fixture = {0};
	struct mak4_task_theme_source source = {
	    &fixture, exists, margins, render
	};
	struct mak4_task_theme *theme;
	struct mak4_task_margins fixed;
	CGImageRef first, second, alias, recovered;
	unsigned queries, metrics;

	theme = mak4_task_theme_create(&source);
	CHECK(theme);
	queries = fixture.queries;
	metrics = fixture.metrics;
	CHECK(!strcmp(mak4_task_theme_prefix(theme, 1, 2, 0), "north-focus"));
	CHECK(!strcmp(mak4_task_theme_prefix(theme, 0, 2, 0), "focus"));
	CHECK(!strcmp(mak4_task_theme_prefix(theme, 1, 2, 1), "north-hover"));
	CHECK(!*mak4_task_theme_prefix(theme, 1, 0, 1));
	CHECK(mak4_task_theme_margins(theme, 1, &fixed) && fixed.top == 6);
	CHECK(queries == fixture.queries && metrics == fixture.metrics);
	first = mak4_task_theme_image(theme, 1, 2, 1, 28, 24, 2);
	second = mak4_task_theme_image(theme, 1, 2, 1, 28, 24, 2);
	alias = mak4_task_theme_image(theme, 1, 1, 1, 28, 24, 2);
	CHECK(first && first == second && first == alias);
	CHECK(fixture.renders == 1 && mak4_task_theme_cached(theme) == 1);
	fixture.fail = 1;
	CHECK(!mak4_task_theme_image(theme, 1, 2, 0, 30, 24, 2));
	CHECK(mak4_task_theme_cached(theme) == 1);
	fixture.fail = 0;
	recovered = mak4_task_theme_image(theme, 1, 2, 0, 30, 24, 2);
	CHECK(recovered && fixture.renders == 3);
	mak4_task_theme_clear(theme);
	mak4_task_theme_clear(theme);
	CHECK(!mak4_task_theme_cached(theme));
	CHECK(CGImageGetWidth(first) == 56);
	mak4_task_theme_destroy(theme);
	CGImageRelease(first);
	CGImageRelease(second);
	CGImageRelease(alias);
	CGImageRelease(recovered);
	puts("PASS: resolved prefixes/margins, fallback aliases,"
	    " shared frames,"
	    " failed-render retry and caller lifetime across cleanup");
	return 0;
}
