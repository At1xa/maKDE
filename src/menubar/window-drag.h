/* Requires stddef.h and stdint.h. */
#ifndef MAK4_WINDOW_DRAG_H
#define MAK4_WINDOW_DRAG_H

#ifdef __cplusplus
extern "C" {
#endif
const char *mak4_window_drag_install(intptr_t slide, double height,
    void (*patch)(uint32_t *, const uint32_t *, size_t));
void mak4_window_drag_remove(void (*patch)(uint32_t *, const uint32_t *, size_t));
int mak4_window_drag_installed(void);
unsigned long mak4_window_drag_calls(void);
#ifdef __cplusplus
}
#endif
#endif
