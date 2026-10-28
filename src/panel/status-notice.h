#ifndef MAK4_STATUS_NOTICE_H
#define MAK4_STATUS_NOTICE_H

struct mak4_status_notice;

#ifdef __cplusplus
extern "C" {
#endif

/* Create and stop on the main queue; unregister before stopping. */
struct mak4_status_notice *mak4_status_notice_create(void (^changed)(void));
void mak4_status_notice_receive(unsigned type, void *bytes, unsigned size,
    void *context);
void mak4_status_notice_stop(struct mak4_status_notice *notice);

#ifdef __cplusplus
}
#endif
#endif
