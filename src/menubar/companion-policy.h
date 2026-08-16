#ifndef MAK4_COMPANION_POLICY_H
#define MAK4_COMPANION_POLICY_H

/* Requires <stddef.h> and <stdint.h>. The caller admits the SkyLight UUID. */
int mak4_companion_policy(intptr_t slide, int retired,
    void (*patch)(uint32_t *, const uint32_t *, size_t));

#endif
