/* Requires objc/runtime.h, sys/types.h, stdint.h and blocks. */
struct mkd_status_launches;
struct mkd_status_launches *mkd_status_launches_create(void);
void mkd_status_launches_stop(struct mkd_status_launches *session);
int mkd_status_launch(struct mkd_status_launches *session, id root, id state,
                      pid_t pid, void (^finished)(int success));

struct mkd_owner_watch;
struct mkd_owner_watch *
mkd_owner_watch_update(struct mkd_owner_watch *, pid_t,
                       void (^)(const struct mkd_owner_watch *));
void mkd_owner_watch_stop(struct mkd_owner_watch *);

uint64_t mkd_status_owner_birth(pid_t);
int mkd_status_record_forget(const char *, pid_t);

struct mkd_status_startup {
	char notice[128];
	int controller, pending;
};
int mkd_status_startup_begin(struct mkd_status_startup *, const char *);
int mkd_status_startup_pending(const struct mkd_status_startup *);
int mkd_status_startup_finish(struct mkd_status_startup *);
