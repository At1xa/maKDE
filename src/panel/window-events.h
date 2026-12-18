enum {
	MKD_WIN_EVENT_DESTROYED = 0x324,
	MKD_WIN_EVENT_MOVED = 0x326,
	MKD_WIN_EVENT_REFRESH = 0x32b,
	MKD_WIN_EVENT_OFFSCREEN = 0x330
};
struct mkd_window_events;
struct mkd_window_events *mkd_window_events_start(void (^)(uint32_t,
                                                             uint32_t));
int mkd_window_events_watch(struct mkd_window_events *, const uint32_t *,
                             size_t);
void mkd_window_events_stop(struct mkd_window_events *);
