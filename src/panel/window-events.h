struct mak4_window_events;
struct mak4_window_events *mak4_window_events_start(void (^)(uint32_t,
                                                             uint32_t));
int mak4_window_events_watch(struct mak4_window_events *, const uint32_t *,
                             size_t);
void mak4_window_events_stop(struct mak4_window_events *);
