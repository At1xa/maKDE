struct mkd_reveal_events;
struct mkd_reveal_events *mkd_reveal_events_start(const char *,
                                                    void (^)(void));
void mkd_reveal_events_stop(struct mkd_reveal_events *);
