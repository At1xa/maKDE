#ifndef MAK4_WINDOW_EVENTS_H
#define MAK4_WINDOW_EVENTS_H

/* Requires stdint.h, size_t and Blocks. Main-queue lifecycle and updates. */
struct mak4_window_events;

#ifdef __cplusplus
extern "C" {
#endif
/* One watcher per process; callbacks run on the main queue. */
struct mak4_window_events *mak4_window_events_start(
    void (^changed)(uint32_t type, uint32_t window));
/* 1 changed, 0 unchanged, -1 refused; a failure preserves the previous set. */
int mak4_window_events_watch(struct mak4_window_events *events,
    const uint32_t *ids, size_t count);
/* Consumes events and cancels queued callbacks; NULL is permitted. */
void mak4_window_events_stop(struct mak4_window_events *events);
#ifdef __cplusplus
}
#endif
#endif
