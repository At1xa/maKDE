#ifndef MAK4_WEAK_IVAR_H
#define MAK4_WEAK_IVAR_H

/* Requires <stddef.h>. Offsets identify pointer-sized weak ivar storage. */

void *mak4_weak_ivar_load(void *object, ptrdiff_t offset);
void mak4_weak_ivar_store(void *object, ptrdiff_t offset, void *value);

#endif
