struct mak4_status_startup {
	char notice[128];
	int controller, pending;
};
int mak4_status_startup_begin(struct mak4_status_startup *, const char *);
int mak4_status_startup_pending(const struct mak4_status_startup *);
int mak4_status_startup_finish(struct mak4_status_startup *);
