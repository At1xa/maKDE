#include <CoreGraphics/CoreGraphics.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../dock/frame.h"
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
exists(void *ctx, const char *prefix)
{
	struct mak4_task_art *art = ctx;
	char name[128];

	if (!art || !art->assets || !prefix)
		return 0;
	if (snprintf(name, sizeof(name), "%s-center", prefix) >=
	    (int)sizeof(name))
		return 0;
	return mak4_frame_assets_find(art->assets, name) != NULL;
}

static int
margins(void *ctx, const char *prefix, struct mak4_task_margins *out)
{
	struct mak4_task_art *art = ctx;
	struct mak4_frame_margins m;

	if (!art || !art->assets || !prefix || !out)
		return 0;
	if (!mak4_frame_assets_margins(art->assets, prefix, &m))
		return 0;
	*out = (struct mak4_task_margins){ m.left, m.top, m.right, m.bottom };
	return 1;
}

static CGImageRef
render(void *ctx, const char *prefix, double w, double h, double scale)
{
	static const char *const edges[4] = { "top", "bottom", "left",
	                                      "right" };
	static const unsigned bits[4] = { MAK4_BORDER_TOP, MAK4_BORDER_BOTTOM,
	                                  MAK4_BORDER_LEFT,
	                                  MAK4_BORDER_RIGHT };
	struct mak4_task_art *art = ctx;
	char name[160], err[256];
	unsigned borders = 0;
	int i;

	if (!art || !art->assets || !prefix)
		return NULL;
	for (i = 0; i < 4; i++)
		if (snprintf(name, sizeof(name), "%s-%s", prefix, edges[i]) <
		            (int)sizeof(name) &&
		    mak4_frame_assets_find(art->assets, name))
			borders |= bits[i];
	return mak4_frame_assets_render_frame(art->assets, prefix, w, h, scale,
	                                      borders, err, sizeof(err));
}

CGContextRef
mak4_task_art_context(size_t w, size_t h)
{
	return mak4_frame_context(w, h);
}

struct mak4_task_art *
mak4_task_art_open(const char *dir)
{
	struct mak4_task_art *art;
	struct mak4_task_theme_source src;
	char err[256];

	if (!dir || !*dir)
		return NULL;
	for (art = themes; art; art = art->next)
		if (!strcmp(art->directory, dir)) {
			art->references++;
			return art;
		}
	if (!(art = calloc(1, sizeof(*art))) ||
	    !(art->directory = strdup(dir)))
		goto fail;
	src = (struct mak4_task_theme_source){ art, exists, margins, render };
	if (!(art->assets = mak4_frame_assets_open(dir, err, sizeof(err)))) {
		fprintf(stderr, "Task artwork (%s): %s\n", dir, err);
		goto fail;
	}
	if (!(art->cache = mak4_task_theme_create(&src))) {
		fprintf(stderr, "Cannot prepare task theme cache for %s\n",
		        dir);
		mak4_frame_assets_close(art->assets);
		goto fail;
	}
	art->references = 1;
	art->next = themes;
	return (themes = art);
fail:
	if (art)
		free(art->directory);
	free(art);
	return NULL;
}

void
mak4_task_art_close(struct mak4_task_art *art)
{
	struct mak4_task_art **link = &themes;

	if (!art || --art->references)
		return;
	while (*link && *link != art)
		link = &(*link)->next;
	if (*link == art)
		*link = art->next;
	mak4_task_theme_destroy(art->cache);
	mak4_frame_assets_close(art->assets);
	free(art->directory);
	free(art);
}

struct mak4_task_insets
mak4_task_art_margins(struct mak4_task_art *art, int top)
{
	struct mak4_task_margins m = { 0 };

	if (art && mak4_task_theme_margins(art->cache, top, &m))
		return (struct mak4_task_insets){ m.left, m.top, m.right,
		                                  m.bottom };
	return (struct mak4_task_insets){ 0 };
}

CGImageRef
mak4_task_art_image(struct mak4_task_art *art, int top, unsigned state,
                    int hover, double w, double h, double scale)
{
	if (!art)
		return NULL;
	return mak4_task_theme_image(art->cache, top, state, hover, w, h,
	                             scale);
}

const char *
mak4_task_art_prefix(struct mak4_task_art *art, int top, unsigned state,
                     int hover)
{
	return art ? mak4_task_theme_prefix(art->cache, top, state, hover) :
	             "";
}

void
mak4_task_art_clear(struct mak4_task_art *art)
{
	if (art)
		mak4_task_theme_clear(art->cache);
}

size_t
mak4_task_art_cached(struct mak4_task_art *art)
{
	return art ? mak4_task_theme_cached(art->cache) : 0;
}
