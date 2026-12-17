enum mkd_owner_state {
	MKD_OWNER_INVALID = -1,
	MKD_OWNER_EXITED,
	MKD_OWNER_UNRECORDED,
	MKD_OWNER_STALE,
	MKD_OWNER_LOADED,
	MKD_OWNER_ACCESSIBLE
};
enum mkd_owner_verdict {
	MKD_OWNER_FAIL,
	MKD_OWNER_NATIVE,
	MKD_OWNER_GONE,
	MKD_OWNER_AX
};
struct mkd_owner {
	int pid;
	enum mkd_owner_state state;
	uint64_t birth;
	char runtime[PATH_MAX];
};
struct mkd_owner_set {
	int *pids;
	size_t count, capacity;
};
struct mkd_owner_app {
	pid_t pid;
	int policy;
	char name[256];
	char exe[256];
	char bundle_id[256];
};
typedef int (*mkd_owner_eligible_fn)(const struct mkd_owner_app *);

int mkd_owner_read(const char *, const char *, int, struct mkd_owner *);
int mkd_owner_write(const char *, const struct mkd_owner *, const char *);
int mkd_owner_wait_exit(int);
int mkd_owner_translated(int);
enum mkd_owner_verdict mkd_owner_unsent(struct mkd_owner *, const char *,
                                          int, int);
int mkd_owner_set_seen(struct mkd_owner_set *, int);
int mkd_owner_set_remove(struct mkd_owner_set *, int);
int mkd_owner_stage_dylib(const char *, const char *, const char *,
                           const char *, char *, size_t, char *, size_t,
                           char *, size_t, char *, size_t, char *, size_t);
char *mkd_owner_sandbox_read(const char *, char *, size_t);
int mkd_title_copy_style(const char *, const char *, const char *,
                          const char *, const char *, char *, size_t);
#ifdef __BLOCKS__
int mkd_owner_batch(int, const char *const *, int (^)(int));
unsigned mkd_owner_run_apps(mkd_owner_eligible_fn, const char *const *,
                             size_t, int (^)(pid_t, const char *, char **),
                             size_t *, char **);
int mkd_owner_watch(mkd_owner_eligible_fn, int,
                     void (^)(const struct mkd_owner_app *, int),
                     void (^)(pid_t));
#ifdef MACH_PORT_NULL
kern_return_t mkd_status_offer(pid_t, const char *,
                                int (^)(mach_port_t, mach_port_t, int *));
int mkd_status_has_host_right(pid_t, const char *);
#endif
#endif
#ifdef DISPATCH_QUEUE_SERIAL
dispatch_queue_t mkd_owner_workq(const char *);
#endif
