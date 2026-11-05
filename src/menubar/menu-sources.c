#include <CoreGraphics/CoreGraphics.h>
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "menu-sources.h"

static struct mak4_menu_source *
bykey(struct mak4_menu_source *v, size_t n, const char *key)
{
	size_t i;

	for (i = 0; i < n; i++)
		if (!strcmp(v[i].key, key))
			return &v[i];
	return NULL;
}

int
mak4_menu_sources_sync(struct mak4_menu_sources *sources,
    const char *const *keys, const CGRect *screens, size_t n)
{
	struct mak4_menu_source *next, *old;
	size_t i;
	int changed;

	changed = n != sources->n;
	if (!(next = calloc(n ? n : 1, sizeof(*next))))
		return -1;
	for (i = 0; i < n; i++) {
		if ((old = bykey(sources->v, sources->n, keys[i]))) {
			next[i] = *old;
			changed |= old != &sources->v[i];
		} else {
			next[i].id = ++sources->next;
			strncpy(next[i].key, keys[i], sizeof(next[i].key) - 1);
			next[i].slot = CGRectNull;
			next[i].popup = NAN;
			changed = 1;
		}
		changed |= !CGRectEqualToRect(next[i].screen, screens[i]);
		next[i].screen = screens[i];
	}
	free(sources->v);
	sources->v = next;
	sources->n = n;
	return changed;
}

struct mak4_menu_source *
mak4_menu_sources_find(struct mak4_menu_sources *sources, uint32_t id)
{
	size_t i;

	for (i = 0; i < sources->n; i++)
		if (sources->v[i].id == id)
			return &sources->v[i];
	return NULL;
}

void
mak4_menu_sources_unplace(struct mak4_menu_sources *sources)
{
	size_t i;

	for (i = 0; i < sources->n; i++) {
		sources->v[i].slot = CGRectNull;
		sources->v[i].popup = NAN;
	}
}

int
mak4_menu_sources_place(struct mak4_menu_sources *sources, uint32_t id,
    CGRect slot, double popup)
{
	struct mak4_menu_source *source;

	if (!(source = mak4_menu_sources_find(sources, id)))
		return 0;
	source->slot = slot;
	source->popup = popup;
	return 1;
}

const struct mak4_menu_source *
mak4_menu_sources_at(const struct mak4_menu_sources *sources,
    CGPoint point, CGPoint *local)
{
	const struct mak4_menu_source *s;
	size_t i;

	for (i = 0; i < sources->n; i++) {
		s = &sources->v[i];
		if (CGRectIsEmpty(s->slot) ||
		    !CGRectContainsPoint(s->slot, point))
			continue;
		*local = CGPointMake(point.x - s->slot.origin.x,
		    point.y - s->slot.origin.y);
		return s;
	}
	return NULL;
}

long
mak4_menu_sources_hit(const struct mak4_menu_sources *sources,
    CGPoint point, const double *x, const double *width, size_t count,
    double height, uint32_t *source)
{
	const struct mak4_menu_source *s;
	CGPoint local;
	size_t j;

	s = mak4_menu_sources_at(sources, point, &local);
	if (!s)
		return -1;
	*source = s->id;
	/* As NSPointInRect: left and bottom in, right and top out. */
	for (j = 0; j < count; j++)
		if (local.x >= x[j] && local.x < x[j] + width[j] &&
		    local.y >= 0 && local.y < height)
			return (long)j;
	return -1;
}

void
mak4_menu_sources_free(struct mak4_menu_sources *sources)
{
	free(sources->v);
	memset(sources, 0, sizeof(*sources));
}
