enum mak4_owner_state {
	MAK4_OWNER_INVALID = -1,
	MAK4_OWNER_EXITED,
	MAK4_OWNER_UNRECORDED,
	MAK4_OWNER_STALE,
	MAK4_OWNER_LOADED,
	MAK4_OWNER_ACCESSIBLE
};
enum mak4_owner_verdict {
	MAK4_OWNER_FAIL,
	MAK4_OWNER_NATIVE,
	MAK4_OWNER_GONE,
	MAK4_OWNER_AX
};
struct mak4_owner {
	int pid;
	enum mak4_owner_state state;
	uint64_t birth;
	char runtime[PATH_MAX];
};
struct mak4_owner_set {
	int *pids;
	size_t count, capacity;
};
struct mak4_owner_app {
	pid_t pid;
	int policy;
	char name[256];
	char exe[256];
	char bundle_id[256];
};
typedef int (*mak4_owner_eligible_fn)(const struct mak4_owner_app *);

int mak4_owner_read(const char *, const char *, int, struct mak4_owner *);
int mak4_owner_write(const char *, const struct mak4_owner *, const char *);
int mak4_owner_wait_exit(int);
enum mak4_owner_verdict mak4_owner_unsent(struct mak4_owner *, const char *,
                                          int, int);
int mak4_owner_set_seen(struct mak4_owner_set *, int);
int mak4_owner_set_remove(struct mak4_owner_set *, int);
int mak4_owner_stage_dylib(const char *, const char *, const char *,
                           const char *, char *, size_t, char *, size_t,
                           char *, size_t, char *, size_t, char *, size_t);
char *mak4_owner_sandbox_read(const char *, char *, size_t);
int mak4_title_copy_style(const char *, const char *, const char *,
                          const char *, const char *, char *, size_t);
#ifdef __BLOCKS__
int mak4_owner_batch(int, const char *const *, int (^)(int));
unsigned mak4_owner_run_apps(mak4_owner_eligible_fn, const char *const *,
                             size_t, int (^)(pid_t, const char *, char **),
                             size_t *, char **);
int mak4_owner_watch(mak4_owner_eligible_fn, int,
                     void (^)(const struct mak4_owner_app *, int),
                     void (^)(pid_t));
#ifdef MACH_PORT_NULL
kern_return_t mak4_status_offer(pid_t, const char *,
                                int (^)(mach_port_t, mach_port_t, int *));
int mak4_status_has_host_right(pid_t, const char *);
#endif
#endif
#ifdef DISPATCH_QUEUE_SERIAL
dispatch_queue_t mak4_owner_workq(const char *);
#endif
