CFSetRef mkd_status_discover(CFSetRef hosted);
int mkd_status_probe_eligible(pid_t pid);
/* Probe asynchronously and report once on the main queue. */
void mkd_status_probe_launch(pid_t pid, int accessory, void (^done)(int));
void mkd_status_probe_cancel(pid_t pid);
void mkd_status_probe_cancel_all(void);
void mkd_status_discovery_set_delays_for_test(const unsigned *delays);
