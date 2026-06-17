/* Requires CoreGraphics and size_t. Render returns a retained image. */
#ifndef MAK4_TASK_THEME_H
#define MAK4_TASK_THEME_H

struct mak4_task_margins { double left, top, right, bottom; };
struct mak4_task_theme;

struct mak4_task_theme_source {
	void *context;
	int (*exists)(void *context, const char *prefix);
	int (*margins)(void *context, const char *prefix,
	    struct mak4_task_margins *margins);
	CGImageRef (*render)(void *context, const char *prefix,
	    double width, double height, double scale);
};

#ifdef __cplusplus
extern "C" {
#endif

struct mak4_task_theme *mak4_task_theme_create(
    const struct mak4_task_theme_source *source);
void mak4_task_theme_destroy(struct mak4_task_theme *theme);
void mak4_task_theme_clear(struct mak4_task_theme *theme);
const char *mak4_task_theme_prefix(const struct mak4_task_theme *theme,
    int top, unsigned state, int hover);
int mak4_task_theme_margins(const struct mak4_task_theme *theme, int top,
    struct mak4_task_margins *margins);
CGImageRef mak4_task_theme_image(struct mak4_task_theme *theme, int top,
    unsigned state, int hover, double width, double height, double scale)
    CF_RETURNS_RETAINED;
size_t mak4_task_theme_cached(const struct mak4_task_theme *theme);

#ifdef __cplusplus
}
#endif
#endif
