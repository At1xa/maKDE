struct mak4_status_launches;
struct mak4_status_launches *mak4_status_launches_create(void);
void mak4_status_launches_stop(struct mak4_status_launches *);
int mak4_status_launch_c(struct mak4_status_launches *, const char *,
                         const char *, pid_t, void (*)(int, void *), void *);
#ifdef __BLOCKS__
int mak4_status_launch(struct mak4_status_launches *, id, id, pid_t,
                       void (^)(int));
#endif
