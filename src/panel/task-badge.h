#ifndef MAK4_TASK_BADGE_H
#define MAK4_TASK_BADGE_H

/* Requires CoreText, CoreGraphics and task-geometry.h. */
struct mak4_badge_colors { double background[3], highlight[3], text[3]; };
struct mak4_badge_layout {
	struct mak4_task_badge_geometry geometry;
	CTLineRef line;
	CGPathRef mask, outer, border;
	double ascent, descent, width;
};

#ifdef __cplusplus
extern "C" {
#endif
struct mak4_badge_colors mak4_badge_colors(const char *path);
void mak4_badge_clear(struct mak4_badge_layout *badge);
/* Zero the layout before first use. Failed preparation preserves it. */
int mak4_badge_prepare(struct mak4_badge_layout *badge, CFStringRef text,
    struct mak4_task_rect box, struct mak4_task_icon icon, CTFontRef family,
    const struct mak4_badge_colors *colors);
void mak4_badge_cut(CGContextRef context,
    const struct mak4_badge_layout *badge);
void mak4_badge_draw(CGContextRef context,
    const struct mak4_badge_layout *badge,
    const struct mak4_badge_colors *colors);
#ifdef __cplusplus
}
#endif
#endif
