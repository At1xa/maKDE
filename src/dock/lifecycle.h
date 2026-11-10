#ifndef MAK4_DOCK_LIFECYCLE_H
#define MAK4_DOCK_LIFECYCLE_H

/* Requires <objc/runtime.h>. */
/* Called on the main thread, while native frame updates are excluded. */
Method dock_method(Class cls, const char *selector, const char *encoding);
id dock_bar_retain(void);
int dock_lifecycle_retire(id bar, const char **error);
void dock_lifecycle_restore(void);
int dock_lifecycle_retired(void);
unsigned long dock_lifecycle_tiles(void);
unsigned long dock_lifecycle_regions(void);
unsigned long dock_lifecycle_rectangles(void);

#endif
