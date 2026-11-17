#ifndef MAK4_OWNER_RECORD_H
#define MAK4_OWNER_RECORD_H

/* Requires limits.h and stdint.h. */

#ifdef __cplusplus
extern "C" {
#endif
enum mak4_owner_state {
	MAK4_OWNER_INVALID = -1,	/* unreadable record or process */
	MAK4_OWNER_EXITED,		/* gone or a zombie */
	MAK4_OWNER_UNRECORDED,		/* no record */
	MAK4_OWNER_STALE,		/* record of another process lifetime */
	MAK4_OWNER_LOADED,		/* record of this lifetime */
	MAK4_OWNER_ACCESSIBLE		/* unloaded, menus reachable by AX */
};

enum mak4_owner_verdict {
	MAK4_OWNER_FAIL,
	MAK4_OWNER_NATIVE,		/* restore: titles already native */
	MAK4_OWNER_GONE,		/* nothing to do: owner exited */
	MAK4_OWNER_AX			/* set: accessibility serves menus */
};

struct mak4_owner {
	int pid;
	enum mak4_owner_state state;
	uint64_t birth;			/* microseconds; 0 when exited */
	char runtime[PATH_MAX];		/* recorded runtime, or "" */
};

/* Classifies pid from directory/PID.loaded; runtime names the
 * accepted directory/RUNTIME-* libraries. Returns owner->state. */
int mak4_owner_read(const char *directory, const char *runtime, int pid,
    struct mak4_owner *owner);
/* Atomically publishes a lifetime record; -1 with errno on failure.
 * A failed publication preserves the previous record. */
int mak4_owner_write(const char *directory, const struct mak4_owner *owner,
    const char *runtime);
int mak4_owner_wait_exit(int pid);
/* Verdict for a command the runtime did not complete; unloaded reports
 * that the runtime is not in the owner and accessibility allows the
 * menu fallback for set. */
enum mak4_owner_verdict mak4_owner_unsent(struct mak4_owner *owner,
    const char *command, int unloaded, int accessibility);
#ifdef __cplusplus
}
#endif

#endif
