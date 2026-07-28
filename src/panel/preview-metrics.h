/* Requires CoreText. Zero-initialize each per-view cache. */
#ifndef MAK4_PREVIEW_METRICS_H
#define MAK4_PREVIEW_METRICS_H

struct mak4_preview_rect { int x, y, w, h; };
struct mak4_preview_insets { int left, top, right, bottom; };
struct mak4_preview_geometry {
	struct mak4_preview_rect frame;
	struct mak4_preview_insets content;
	unsigned borders;
};

struct mak4_preview_metrics {
	double width, height;
	int valid;
	struct mak4_preview_geometry geometry;
};

struct mak4_preview_clock {
	CTLineRef time, date;
	double width, height, content_height, bottom;
};

#ifdef __cplusplus
extern "C" {
#endif

const struct mak4_preview_geometry *mak4_preview_geometry_get(
    struct mak4_preview_metrics *cache, double width, double height,
    void (*resolve)(void *, double, double, struct mak4_preview_geometry *),
    void *context);
int mak4_preview_clock_changed(struct mak4_preview_clock *cache,
    CTLineRef time, CTLineRef date, double width, double height,
    double content_height, double bottom);
void mak4_preview_clock_clear(struct mak4_preview_clock *cache);

#ifdef __cplusplus
}
#endif
#endif
