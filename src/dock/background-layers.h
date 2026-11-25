#ifndef MAK4_BACKGROUND_LAYERS_H
#define MAK4_BACKGROUND_LAYERS_H

void mak4_background_detach(unsigned slot, void *layer);
void mak4_background_restore(void);
int mak4_background_detached(void);
#endif
