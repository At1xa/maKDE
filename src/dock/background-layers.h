#ifndef MAK4_BACKGROUND_LAYERS_H
#define MAK4_BACKGROUND_LAYERS_H

#ifdef __cplusplus
extern "C" {
#endif
void mak4_background_detach(unsigned slot, void *layer);
void mak4_background_restore(void);
int mak4_background_detached(void);
#ifdef __cplusplus
}
#endif
#endif
