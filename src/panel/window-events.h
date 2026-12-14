struct mkd_window_events;
struct mkd_window_events *mkd_window_events_start(void (^)(uint32_t,
                                                             uint32_t));
int mkd_window_events_watch(struct mkd_window_events *, const uint32_t *,
                             size_t);
void mkd_window_events_stop(struct mkd_window_events *);
