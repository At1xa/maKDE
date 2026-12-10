#include <CoreGraphics/CoreGraphics.h>
#include <objc/runtime.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../menubar/panel-geometry.h"
#include "../menubar/surface.h"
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

static unsigned selection(int top, unsigned state, int hover) { return (!!top * STATES + state) * 2 + !!hover; }

static int resolve(struct mak4_task_theme *t, int top, unsigned state, int hover, char name[32]) {
	static const char *bases[STATES] = { "", "normal", "focus", "minimized", "attention" };
	const char *edge = top ? "north-" : "south-", *base = bases[state], *cands[3];
	char hovered[24];
	size_t count = 0;
	if (hover) {
		snprintf(hovered, sizeof(hovered), "%s-hover", *base ? base : "launcher");
		cands[count++] = hovered;
		if (*base) cands[count++] = "hover";
	}
	cands[count++] = base;
	for (size_t i = 0; i < count; ++i) {
		snprintf(name, 32, "%s%s", edge, cands[i]);
		if (t->source.exists(t->source.context, name)) return 1;
		snprintf(name, 32, "%s", cands[i]);
		if (t->source.exists(t->source.context, name)) return 1;
	}
	return 0;
}

struct mak4_task_theme *mak4_task_theme_create(const struct mak4_task_theme_source *src) {
	struct mak4_task_theme *t;
	char name[32];
	if (!src || !src->exists || !src->margins || !src->render || !(t = calloc(1, sizeof(*t)))) return NULL;
	t->source = *src;
	for (unsigned idx = 0; idx < COMBINATIONS; ++idx) {
		size_t i;
		t->selection[idx] = -1;
		if (!resolve(t, idx / (STATES * 2), idx / 2 % STATES, idx % 2, name)) continue;
		for (i = 0; i < t->count; ++i) if (!strcmp(t->names[i], name)) break;
		if (i == t->count) strcpy(t->names[t->count++], name);
		t->selection[idx] = i;
	}
	for (unsigned top = 0; top < 2; ++top) {
		unsigned idx = selection(top, 1, 0);
		if (t->selection[idx] >= 0)
			t->have_margins[top] = src->margins(src->context, t->names[t->selection[idx]], &t->margins[top]);
	}
	return t;
}

void mak4_task_theme_clear(struct mak4_task_theme *t) { if (t) mak4_raster_clear(&t->images); }
void mak4_task_theme_destroy(struct mak4_task_theme *t) { if (t) { mak4_task_theme_clear(t); free(t); } }
size_t mak4_task_theme_cached(const struct mak4_task_theme *t) { return t ? t->images.count : 0; }

const char *mak4_task_theme_prefix(const struct mak4_task_theme *t, int top, unsigned state, int hover) {
	int idx;
	if (!t || state >= STATES) return "";
	idx = t->selection[selection(top, state, hover)];
	return idx >= 0 ? t->names[idx] : "";
}

int mak4_task_theme_margins(const struct mak4_task_theme *t, int top, struct mak4_task_margins *m) {
	if (!t || !t->have_margins[!!top]) return 0;
	*m = t->margins[!!top];
	return 1;
}

CGImageRef mak4_task_theme_image(struct mak4_task_theme *t, int top, unsigned state, int hover, double w, double h, double sc) {
	const char *prefix = mak4_task_theme_prefix(t, top, state, hover);
	struct mak4_raster_key key;
	CGImageRef img;
	if (!*prefix) return NULL;
	key = (struct mak4_raster_key){"", t->selection[selection(top, state, hover)], 0, 0, w, h, sc};
	if ((img = mak4_raster_get(&t->images, &key))) return img;
	if ((img = t->source.render(t->source.context, prefix, w, h, sc))) mak4_raster_put(&t->images, &key, img, SIZE_MAX, 32);
	return img;
}
