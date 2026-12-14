/* Requires objc/runtime.h, sys/types.h and blocks. */
struct mak4_status_launches;
struct mak4_status_launches *mak4_status_launches_create(void);
void mak4_status_launches_stop(struct mak4_status_launches *session);
int mak4_status_launch(struct mak4_status_launches *session, id root, id state,
                       pid_t pid, void (^finished)(int success));
