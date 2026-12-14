/* Requires objc/runtime.h, sys/types.h and blocks. */
struct mkd_status_launches;
struct mkd_status_launches *mkd_status_launches_create(void);
void mkd_status_launches_stop(struct mkd_status_launches *session);
int mkd_status_launch(struct mkd_status_launches *session, id root, id state,
                       pid_t pid, void (^finished)(int success));
