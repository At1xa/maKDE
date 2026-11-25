#ifndef MAK4_SPACE_FRONTS_H
#define MAK4_SPACE_FRONTS_H

/* Requires objc/runtime.h. Read-only native window discovery, main thread. */
struct mak4_space_state;
void mak4_space_seed_fronts(struct mak4_space_state *state, id topology);

#endif
