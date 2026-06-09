#ifndef MAK4_STATUS_NOTICE_H
#define MAK4_STATUS_NOTICE_H

struct mak4_status_notice;

#ifdef __cplusplus
extern "C" {
#endif

/* Start and stop on the main queue. Stop cancels queued and late callbacks. */
struct mak4_status_notice *mak4_status_notice_start(void (^changed)(void));
void mak4_status_notice_stop(struct mak4_status_notice *notice);

#ifdef __cplusplus
}
#endif
#endif
