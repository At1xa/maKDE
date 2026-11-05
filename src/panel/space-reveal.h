#ifndef MAK4_SPACE_REVEAL_H
#define MAK4_SPACE_REVEAL_H

/* Requires stdint.h. Main thread only. */
#ifdef __cplusplus
extern "C" {
#endif
/* A valid amount, or -1 when unavailable. Performs a WindowServer request. */
double mak4_space_reveal_read(uint64_t space);
#ifdef __cplusplus
}
#endif
#endif
