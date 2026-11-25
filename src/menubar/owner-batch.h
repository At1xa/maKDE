#ifndef MAK4_OWNER_BATCH_H
#define MAK4_OWNER_BATCH_H

/* Returns failed owner count, or -1 before any callback on invalid input. */
int mak4_owner_batch(int argc, const char *const *argv,
    int (^apply)(int pid));

#endif
