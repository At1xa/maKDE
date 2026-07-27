#include <CoreGraphics/CoreGraphics.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../menubar/raster-cache.h"
#include "task-theme.h"

#define STATES 5
#define COMBINATIONS (2 * STATES * 2)

struct mak4_task_theme {
	struct mak4_task_theme_source source;
	char names[COMBINATIONS][32];
	int selection[COMBINATIONS];
	size_t count;
	struct mak4_task_margins margins[2];
	int have_margins[2];
	struct mak4_raster_cache images;
};

static unsigned
selection(int top, unsigned state, int hover)
{
	return (!!top * STATES + state) * 2 + !!hover;
}

static int
resolve(struct mak4_task_theme *theme, int top, unsigned state,
    int hover, char name[32])
{
	static const char *bases[STATES] = {
	    "", "normal", "focus", "minimized", "attention"
	};
	const char *edge = top ? "north-" : "south-";
	const char *base = bases[state], *candidates[3];
	char hovered[24];
	size_t count = 0, i;

	if (hover) {
		snprintf(hovered, sizeof(hovered), "%s-hover",
		    *base ? base : "launcher");
		candidates[count++] = hovered;
		if (*base)
			candidates[count++] = "hover";
	}
	candidates[count++] = base;
	for (i = 0; i < count; ++i) {
		snprintf(name, 32, "%s%s", edge, candidates[i]);
		if (theme->source.exists(theme->source.context, name))
			return 1;
		snprintf(name, 32, "%s", candidates[i]);
		if (theme->source.exists(theme->source.context, name))
			return 1;
	}
	return 0;
}

struct mak4_task_theme *
mak4_task_theme_create(const struct mak4_task_theme_source *source)
{
	struct mak4_task_theme *theme;
	unsigned top, state, hover, index;
	size_t i;
	char name[32];

	if (!source || !source->exists || !source->margins || !source->render)
		return NULL;
	theme = calloc(1, sizeof(*theme));
	if (!theme)
		return NULL;
	theme->source = *source;
	for (index = 0; index < COMBINATIONS; ++index) {
		top = index / (STATES * 2);
		state = index / 2 % STATES;
		hover = index % 2;
		theme->selection[index] = -1;
		if (!resolve(theme, top, state, hover, name))
			continue;
		for (i = 0; i < theme->count; ++i)
			if (!strcmp(theme->names[i], name))
				break;
		if (i == theme->count)
			strcpy(theme->names[theme->count++], name);
		theme->selection[index] = i;
	}
	for (top = 0; top < 2; ++top) {
		index = selection(top, 1, 0);
		if (theme->selection[index] >= 0)
			theme->have_margins[top] = source->margins(
			    source->context,
			    theme->names[theme->selection[index]],
			    &theme->margins[top]);
	}
	return theme;
}

void
mak4_task_theme_clear(struct mak4_task_theme *theme)
{
	if (theme)
		mak4_raster_clear(&theme->images);
}

void
mak4_task_theme_destroy(struct mak4_task_theme *theme)
{
	if (!theme)
		return;
	mak4_task_theme_clear(theme);
	free(theme);
}

const char *
mak4_task_theme_prefix(const struct mak4_task_theme *theme, int top,
    unsigned state, int hover)
{
	int index;

	if (!theme || state >= STATES)
		return "";
	index = theme->selection[selection(top, state, hover)];
	return index >= 0 ? theme->names[index] : "";
}

int
mak4_task_theme_margins(const struct mak4_task_theme *theme, int top,
    struct mak4_task_margins *margins)
{
	if (!theme || !theme->have_margins[!!top])
		return 0;
	*margins = theme->margins[!!top];
	return 1;
}

CGImageRef
mak4_task_theme_image(struct mak4_task_theme *theme, int top,
    unsigned state, int hover, double width, double height, double scale)
{
	const char *prefix;
	struct mak4_raster_key key;
	CGImageRef image;
	int index;

	prefix = mak4_task_theme_prefix(theme, top, state, hover);
	if (!*prefix)
		return NULL;
	index = theme->selection[selection(top, state, hover)];
	key = (struct mak4_raster_key){"", index, 0, 0, width, height, scale};
	image = mak4_raster_get(&theme->images, &key);
	if (image)
		return image;
	image = theme->source.render(theme->source.context, prefix,
	    width, height, scale);
	if (image)
		mak4_raster_put(&theme->images, &key, image, SIZE_MAX, 32);
	return image;
}

size_t
mak4_task_theme_cached(const struct mak4_task_theme *theme)
{
	return theme ? theme->images.count : 0;
}
