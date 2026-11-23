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

struct mkd_status_notice;
struct mkd_status_notice *mkd_status_notice_start(void (^)(void));
void mkd_status_notice_stop(struct mkd_status_notice *);

struct mkd_window_moves;
struct mkd_window_moves *mkd_window_moves_create(void (^)(void));
void mkd_window_moves_watch(struct mkd_window_moves *, pid_t);
void mkd_window_moves_forget(struct mkd_window_moves *, pid_t);
size_t mkd_window_moves_count(const struct mkd_window_moves *);
void mkd_window_moves_destroy(struct mkd_window_moves *);
