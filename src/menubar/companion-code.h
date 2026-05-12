#ifndef MAK4_COMPANION_CODE_H
#define MAK4_COMPANION_CODE_H

/* Requires <stddef.h> and <stdint.h>; caller admits the SkyLight UUID. */
int mak4_companion_installed(intptr_t slide);
uint32_t *mak4_companion_site(intptr_t slide);
int mak4_companion_patch(intptr_t slide, uintptr_t target,
    void (*patch)(uint32_t *, const uint32_t *, size_t));

#endif
