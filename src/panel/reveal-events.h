struct mak4_reveal_events;
struct mak4_reveal_events *mak4_reveal_events_start(const char *,
                                                    void (^)(void));
void mak4_reveal_events_stop(struct mak4_reveal_events *);
