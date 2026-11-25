#ifndef MAK4_STATUS_STARTUP_H
#define MAK4_STATUS_STARTUP_H

struct mak4_status_startup {
	char notice[128];
	int controller, pending;
};

int mak4_status_startup_begin(struct mak4_status_startup *state,
    const char *token);
int mak4_status_startup_pending(const struct mak4_status_startup *state);
int mak4_status_startup_finish(struct mak4_status_startup *state);

#endif
