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

static unsigned selection(int top, unsigned state, int hover) {
	return (!!top * STATES + state) * 2 + !!hover;
}

static int
resolve(struct mak4_task_theme *theme, int top, unsigned state, int hover, char name[32])
{
	static const char *bases[STATES] = { "", "normal", "focus", "minimized", "attention" };
	const char *edge = top ? "north-" : "south-", *base = bases[state], *candidates[3];
	char hovered[24];
	size_t count = 0;

	if (hover) {
		snprintf(hovered, sizeof(hovered), "%s-hover", *base ? base : "launcher");
		candidates[count++] = hovered;
		if (*base) candidates[count++] = "hover";
	}
	candidates[count++] = base;
	for (size_t i = 0; i < count; ++i) {
		snprintf(name, 32, "%s%s", edge, candidates[i]);
		if (theme->source.exists(theme->source.context, name)) return 1;
		snprintf(name, 32, "%s", candidates[i]);
		if (theme->source.exists(theme->source.context, name)) return 1;
	}
	return 0;
}

struct mak4_task_theme *
mak4_task_theme_create(const struct mak4_task_theme_source *source)
{
	struct mak4_task_theme *theme;
	char name[32];

	if (!source || !source->exists || !source->margins || !source->render ||
	    !(theme = calloc(1, sizeof(*theme))))
		return NULL;
	theme->source = *source;
	for (unsigned index = 0; index < COMBINATIONS; ++index) {
		unsigned top = index / (STATES * 2), state = index / 2 % STATES, hover = index % 2;
		size_t i;
		theme->selection[index] = -1;
		if (!resolve(theme, top, state, hover, name)) continue;
		for (i = 0; i < theme->count; ++i)
			if (!strcmp(theme->names[i], name)) break;
		if (i == theme->count) strcpy(theme->names[theme->count++], name);
		theme->selection[index] = i;
	}
	for (unsigned top = 0; top < 2; ++top) {
		unsigned idx = selection(top, 1, 0);
		if (theme->selection[idx] >= 0)
			theme->have_margins[top] = source->margins(source->context,
			    theme->names[theme->selection[idx]], &theme->margins[top]);
	}
	return theme;
}

void mak4_task_theme_clear(struct mak4_task_theme *t) { if (t) mak4_raster_clear(&t->images); }
void mak4_task_theme_destroy(struct mak4_task_theme *t) { if (t) { mak4_task_theme_clear(t); free(t); } }

const char *
mak4_task_theme_prefix(const struct mak4_task_theme *theme, int top, unsigned state, int hover)
{
	int index;
	if (!theme || state >= STATES) return "";
	index = theme->selection[selection(top, state, hover)];
	return index >= 0 ? theme->names[index] : "";
}

int
mak4_task_theme_margins(const struct mak4_task_theme *theme, int top, struct mak4_task_margins *margins)
{
	if (!theme || !theme->have_margins[!!top]) return 0;
	*margins = theme->margins[!!top];
	return 1;
}

CGImageRef
mak4_task_theme_image(struct mak4_task_theme *theme, int top,
    unsigned state, int hover, double width, double height, double scale)
{
	const char *prefix = mak4_task_theme_prefix(theme, top, state, hover);
	struct mak4_raster_key key;
	CGImageRef image;

	if (!*prefix) return NULL;
	key = (struct mak4_raster_key){"", theme->selection[selection(top, state, hover)],
	    0, 0, width, height, scale};
	if ((image = mak4_raster_get(&theme->images, &key))) return image;
	if ((image = theme->source.render(theme->source.context, prefix, width, height, scale)))
		mak4_raster_put(&theme->images, &key, image, SIZE_MAX, 32);
	return image;
}

size_t mak4_task_theme_cached(const struct mak4_task_theme *t) { return t ? t->images.count : 0; }
