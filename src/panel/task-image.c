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

	if (!art || !art->assets || !prefix)
		return 0;
	if (snprintf(name, sizeof(name), "%s-center", prefix) >=
	    (int)sizeof(name))
		return 0;
	return mak4_frame_assets_find(art->assets, name) != NULL;
}

static int
margins(void *context, const char *prefix, struct mak4_task_margins *out)
{
	struct mak4_task_art *art = context;
	struct mak4_frame_margins m;

	if (!art || !art->assets || !prefix || !out)
		return 0;
	if (!mak4_frame_assets_margins(art->assets, prefix, &m))
		return 0;
	out->left = m.left;
	out->top = m.top;
	out->right = m.right;
	out->bottom = m.bottom;
	return 1;
}

static CGImageRef
render(void *context, const char *prefix, double w, double h, double scale)
{
	struct mak4_task_art *art = context;
	char path[512], err[256];

	if (!art || !art->assets || !prefix)
		return NULL;
	/* KSvg exports whole frames only for integral task sizes. */
	if (w == round(w) && h == round(h) &&
	    snprintf(path, sizeof(path), "%s/frames/%s-%gx%g@%g.png",
	    art->directory, prefix, w, h, scale) < (int)sizeof(path)) {
		CGImageRef image = mak4_image_load(path);
		if (image)
			return image;
	}
	return mak4_frame_assets_render_frame(art->assets, prefix, w, h, scale,
	    MAK4_BORDER_ALL, err, sizeof(err));
}

CGContextRef
mak4_task_art_context(size_t width, size_t height)
{
	return mak4_frame_context(width, height);
}

struct mak4_task_art *
mak4_task_art_open(const char *directory)
{
	struct mak4_task_art *art;
	struct mak4_task_theme_source source;
	char err[256];

	if (!directory || !*directory)
		return NULL;
	for (art = themes; art; art = art->next) {
		if (!strcmp(art->directory, directory)) {
			art->references++;
			return art;
		}
	}
	if (!(art = calloc(1, sizeof(*art))))
		return NULL;
	if (!(art->directory = strdup(directory))) {
		free(art);
		return NULL;
	}
	art->assets = mak4_frame_assets_open(directory, err, sizeof(err));
	if (!art->assets) {
		fprintf(stderr, "Task artwork (%s): %s\n", directory, err);
		free(art->directory);
		free(art);
		return NULL;
	}
	source.context = art;
	source.exists = exists;
	source.margins = margins;
	source.render = render;
	art->cache = mak4_task_theme_create(&source);
	if (!art->cache) {
		fprintf(stderr, "Cannot prepare task theme cache for %s\n",
		    directory);
		mak4_frame_assets_close(art->assets);
		free(art->directory);
		free(art);
		return NULL;
	}
	art->references = 1;
	art->next = themes;
	themes = art;
	return art;
}

void
mak4_task_art_close(struct mak4_task_art *art)
{
	struct mak4_task_art **link;

	if (!art || --art->references)
		return;
	link = &themes;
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
	struct mak4_task_margins m = {0};
	struct mak4_task_insets out = {0};

	if (!art || !mak4_task_theme_margins(art->cache, top, &m))
		return out;
	out.left = m.left;
	out.top = m.top;
	out.right = m.right;
	out.bottom = m.bottom;
	return out;
}

CGImageRef
mak4_task_art_image(struct mak4_task_art *art, int top, unsigned state,
    int hover, double width, double height, double scale)
{
	if (!art)
		return NULL;
	return mak4_task_theme_image(art->cache, top, state, hover, width,
	    height, scale);
}

const char *
mak4_task_art_prefix(struct mak4_task_art *art, int top, unsigned state,
    int hover)
{
	if (!art)
		return "";
	return mak4_task_theme_prefix(art->cache, top, state, hover);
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
