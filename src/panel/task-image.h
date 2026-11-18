#ifndef MAK4_TASK_IMAGE_H
#define MAK4_TASK_IMAGE_H

/* Requires CoreGraphics, size_t and task-geometry.h. Main-thread handles share
 * decoded artwork and rendered frames until their last view releases them. */
struct mak4_task_art;
enum { MAK4_TASK_LAUNCHER, MAK4_TASK_NORMAL, MAK4_TASK_FOCUS,
    MAK4_TASK_MINIMIZED, MAK4_TASK_ATTENTION };
#ifdef __cplusplus
extern "C" {
#endif
struct mak4_task_art *mak4_task_art_open(const char *directory);
CGContextRef mak4_task_art_context(size_t width, size_t height);
void mak4_task_art_close(struct mak4_task_art *art);
struct mak4_task_insets mak4_task_art_margins(struct mak4_task_art *art, int top);
CGImageRef mak4_task_art_image(struct mak4_task_art *art, int top,
    unsigned state, int hover, double width, double height, double scale);
const char *mak4_task_art_prefix(struct mak4_task_art *art, int top,
    unsigned state, int hover);
void mak4_task_art_clear(struct mak4_task_art *art);
size_t mak4_task_art_cached(struct mak4_task_art *art);
#ifdef __cplusplus
}
#endif
#endif
