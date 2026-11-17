#ifndef MAK4_REVEAL_EVENTS_H
#define MAK4_REVEAL_EVENTS_H

#ifdef __cplusplus
extern "C" {
#endif

struct mak4_reveal_events;
/* Main run loop only, including event tracking and modal presentation. */
struct mak4_reveal_events *mak4_reveal_events_start(const char *name,
    void (^changed)(void));
void mak4_reveal_events_stop(struct mak4_reveal_events *events);

#ifdef __cplusplus
}
#endif
#endif
