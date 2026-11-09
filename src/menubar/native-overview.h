#ifndef MAK4_NATIVE_OVERVIEW_H
#define MAK4_NATIVE_OVERVIEW_H

#include <ApplicationServices/ApplicationServices.h>
#include <sys/types.h>

#ifdef __cplusplus
extern "C" {
#endif

struct mak4_overview {
	AXObserverRef observer;
	AXUIElementRef application;
	pid_t pid;
	int showing;
	unsigned int generation;
	void (^changed)(int);
};

int mak4_overview_active(const struct mak4_overview *overview);
void mak4_overview_start(struct mak4_overview *overview, int sync_seed,
    void (^callback)(int));
void mak4_overview_refresh(struct mak4_overview *overview, int sync_seed);
void mak4_overview_stop(struct mak4_overview *overview);

#ifdef __cplusplus
}
#endif

#endif
