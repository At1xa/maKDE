struct mak4_owner_watch;
struct mak4_owner_watch *
mak4_owner_watch_update(struct mak4_owner_watch *, pid_t,
                        void (^)(const struct mak4_owner_watch *));
void mak4_owner_watch_stop(struct mak4_owner_watch *);
