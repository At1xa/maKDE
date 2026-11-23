#include <CoreGraphics/CoreGraphics.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../dock/frame.h"
#include "../image.h"
#include "task-geometry.h"
#include "task-image.h"
#include "task-theme.h"

struct mak4_task_art {
	struct mak4_frame_assets *assets;
	char *directory;
	struct mak4_task_theme *cache;
	struct mak4_task_art *next;
	unsigned references;
};

static struct mak4_task_art *themes;

static int
exists(void *context, const char *prefix)
{
	struct mak4_task_art *art = context;
	char name[128];
	if (!art || !art->assets || !prefix ||
	    snprintf(name, sizeof(name), "%s-center", prefix) >= (int)sizeof(name))
		return 0;
	return mak4_frame_assets_find(art->assets, name) != NULL;
}

static int
margins(void *context, const char *prefix, struct mak4_task_margins *out)
{
	struct mak4_task_art *art = context;
	struct mak4_frame_margins m;
	if (!art || !art->assets || !prefix || !out ||
	    !mak4_frame_assets_margins(art->assets, prefix, &m))
		return 0;
	*out = (struct mak4_task_margins){m.left, m.top, m.right, m.bottom};
	return 1;
}

static CGImageRef
render(void *context, const char *prefix, double w, double h, double scale)
{
	struct mak4_task_art *art = context;
	char path[512], err[256];
	CGImageRef image;

	if (!art || !art->assets || !prefix) return NULL;
	if (w == round(w) && h == round(h) &&
	    snprintf(path, sizeof(path), "%s/frames/%s-%gx%g@%g.png",
	    art->directory, prefix, w, h, scale) < (int)sizeof(path) &&
	    (image = mak4_image_load(path)))
		return image;
	return mak4_frame_assets_render_frame(art->assets, prefix, w, h, scale,
	    MAK4_BORDER_ALL, err, sizeof(err));
}

CGContextRef mak4_task_art_context(size_t w, size_t h) { return mak4_frame_context(w, h); }

struct mak4_task_art *
mak4_task_art_open(const char *directory)
{
	struct mak4_task_art *art;
	struct mak4_task_theme_source source = {0};
	char err[256];

	if (!directory || !*directory) return NULL;
	for (art = themes; art; art = art->next) {
		if (!strcmp(art->directory, directory)) {
			art->references++;
			return art;
		}
	}
	if (!(art = calloc(1, sizeof(*art))) || !(art->directory = strdup(directory))) {
		free(art);
		return NULL;
	}
	if (!(art->assets = mak4_frame_assets_open(directory, err, sizeof(err)))) {
		fprintf(stderr, "Task artwork (%s): %s\n", directory, err);
		goto fail;
	}
	source = (struct mak4_task_theme_source){art, exists, margins, render};
	if (!(art->cache = mak4_task_theme_create(&source))) {
		fprintf(stderr, "Cannot prepare task theme cache for %s\n", directory);
		mak4_frame_assets_close(art->assets);
		goto fail;
	}
	art->references = 1;
	art->next = themes;
	return (themes = art);
fail:
	free(art->directory);
	free(art);
	return NULL;
}

void
mak4_task_art_close(struct mak4_task_art *art)
{
	struct mak4_task_art **link = &themes;
	if (!art || --art->references) return;
	while (*link && *link != art) link = &(*link)->next;
	if (*link == art) *link = art->next;
	mak4_task_theme_destroy(art->cache);
	mak4_frame_assets_close(art->assets);
	free(art->directory);
	free(art);
}

struct mak4_task_insets
mak4_task_art_margins(struct mak4_task_art *art, int top)
{
	struct mak4_task_margins m = {0};
	struct mak4_task_insets out = {0};
	if (art && mak4_task_theme_margins(art->cache, top, &m))
		out = (struct mak4_task_insets){m.left, m.top, m.right, m.bottom};
	return out;
}

CGImageRef mak4_task_art_image(struct mak4_task_art *a, int t, unsigned s, int h,
    double w, double ht, double sc) {
	return a ? mak4_task_theme_image(a->cache, t, s, h, w, ht, sc) : NULL;
}
const char *mak4_task_art_prefix(struct mak4_task_art *a, int t, unsigned s, int h) {
	return a ? mak4_task_theme_prefix(a->cache, t, s, h) : "";
}
void mak4_task_art_clear(struct mak4_task_art *a) { if (a) mak4_task_theme_clear(a->cache); }
size_t mak4_task_art_cached(struct mak4_task_art *a) { return a ? mak4_task_theme_cached(a->cache) : 0; }
