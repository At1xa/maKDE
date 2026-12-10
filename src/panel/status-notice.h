struct mak4_status_notice;
struct mak4_status_notice *mak4_status_notice_start(void (^)(void));
void mak4_status_notice_stop(struct mak4_status_notice *);
