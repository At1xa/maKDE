/* Requires CoreFoundation and sys/types.h. Main thread only. */
#ifndef MAK4_SPACE_STATE_H
#define MAK4_SPACE_STATE_H

struct mak4_docking;
struct mak4_space_state { struct mak4_space_entry *entries; };

#ifdef __cplusplus
extern "C" {
#endif

pid_t mak4_space_front(const struct mak4_space_state *, const char *);
pid_t mak4_space_owner(const struct mak4_space_state *, const char *);
size_t mak4_space_count(const struct mak4_space_state *);
void mak4_space_set_front(struct mak4_space_state *, const char *, pid_t);
pid_t mak4_space_select_owner(struct mak4_space_state *, const char *, pid_t);
void mak4_space_forget_pid(struct mak4_space_state *, pid_t);
/* Empty or unavailable topology preserves all saved state. */
void mak4_space_retain(struct mak4_space_state *, struct mak4_docking *,
    CFSetRef keys);
CFStringRef mak4_space_fronts(const struct mak4_space_state *)
    CF_RETURNS_RETAINED;
void mak4_space_clear(struct mak4_space_state *);

#ifdef __cplusplus
}
#endif
#endif
