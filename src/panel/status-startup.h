struct mkd_status_startup {
	char notice[128];
	int controller, pending;
};
int mkd_status_startup_begin(struct mkd_status_startup *, const char *);
int mkd_status_startup_pending(const struct mkd_status_startup *);
int mkd_status_startup_finish(struct mkd_status_startup *);
