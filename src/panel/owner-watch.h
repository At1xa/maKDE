struct mkd_owner_watch;
struct mkd_owner_watch *
mkd_owner_watch_update(struct mkd_owner_watch *, pid_t,
                        void (^)(const struct mkd_owner_watch *));
void mkd_owner_watch_stop(struct mkd_owner_watch *);
