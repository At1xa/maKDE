struct mkd_status_notice;
struct mkd_status_notice *mkd_status_notice_start(void (^)(void));
void mkd_status_notice_stop(struct mkd_status_notice *);
