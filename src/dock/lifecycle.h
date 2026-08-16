#ifndef MAK4_DOCK_LIFECYCLE_H
#define MAK4_DOCK_LIFECYCLE_H

/* Requires <stdint.h>. */
/* Called on the main thread, with the animation mutex held. */
int dock_lifecycle_retire(intptr_t slide, const char **error);
void dock_lifecycle_restore(void);
int dock_lifecycle_retired(void);
unsigned long dock_lifecycle_tiles(void);
unsigned long dock_lifecycle_regions(void);
unsigned long dock_lifecycle_rectangles(void);

#endif
