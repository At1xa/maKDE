#ifndef MAK4_OWNER_SET_H
#define MAK4_OWNER_SET_H

/* Requires stddef.h. Confined to the observer's thread. */
struct mak4_owner_set {
	struct mak4_owner_member *members;
	size_t count, capacity;
};

#ifdef __cplusplus
extern "C" {
#endif
void mak4_owner_set_begin(struct mak4_owner_set *set);
/* Returns 1 for a new owner, 0 for a known owner, -1 on allocation failure. */
int mak4_owner_set_seen(struct mak4_owner_set *set, int pid);
int mak4_owner_set_remove(struct mak4_owner_set *set, int pid);
void mak4_owner_set_end(struct mak4_owner_set *set, void (^exited)(int));
void mak4_owner_set_clear(struct mak4_owner_set *set);
#ifdef __cplusplus
}
#endif
#endif
