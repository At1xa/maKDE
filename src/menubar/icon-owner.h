#ifndef MAK4_ICON_OWNER_H
#define MAK4_ICON_OWNER_H

#include <objc/objc.h>

#ifdef __cplusplus
extern "C" {
#endif
id mak4_icon_owner_find(const char *autosave);
id mak4_icon_owner_get(unsigned kind);
void mak4_icon_owner_set(unsigned kind, id item);
id mak4_icon_owner_host(id item);
int mak4_icon_owner_attached(unsigned kind, id overlay);
/* An absent slot may remain armed; an existing slot must own its replacement. */
int mak4_icon_owner_applied(unsigned kind, id overlay, const char *autosave);
double mak4_icon_owner_scale(unsigned kind);
void mak4_icon_owner_watch(void (*changed)(void));
/* Stops watching and releases what this module owns. */
void mak4_icon_owner_clear(void);
#ifdef __cplusplus
}
#endif
#endif
