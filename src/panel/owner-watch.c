#include <Block.h>
#include <dispatch/dispatch.h>
#include <stdint.h>
#include <stdlib.h>
#include <sys/types.h>

#include "owner-watch.h"
#include "status-record.h"

struct mak4_owner_watch {
	dispatch_source_t source;
	void (^exited)(const struct mak4_owner_watch *);
	pid_t pid;
	uint64_t birth;
	int cancelled;
};

void
mak4_owner_watch_stop(struct mak4_owner_watch *watch)
{
	if (watch && !watch->cancelled) {
		watch->cancelled = 1;
		dispatch_source_cancel(watch->source);
	}
}

struct mak4_owner_watch *
mak4_owner_watch_update(struct mak4_owner_watch *old, pid_t pid,
    void (^exited)(const struct mak4_owner_watch *))
{
	struct mak4_owner_watch *watch;
	uint64_t birth;

	if (pid <= 0 || !exited) {
		mak4_owner_watch_stop(old);
		return NULL;
	}
	birth = mak4_status_owner_birth(pid);
	if (old && !old->cancelled && old->pid == pid && birth &&
	    old->birth == birth)
		return old;
	mak4_owner_watch_stop(old);
	watch = calloc(1, sizeof(*watch));
	if (!watch)
		return NULL;
	watch->source = dispatch_source_create(DISPATCH_SOURCE_TYPE_PROC,
	    (uintptr_t)pid, DISPATCH_PROC_EXIT, dispatch_get_main_queue());
	if (!watch->source) {
		free(watch);
		return NULL;
	}
	watch->exited = Block_copy(exited);
	if (!watch->exited) {
		dispatch_source_cancel(watch->source);
		dispatch_resume(watch->source);
		dispatch_release(watch->source);
		free(watch);
		return NULL;
	}
	watch->pid = pid;
	watch->birth = birth;
	dispatch_source_set_event_handler(watch->source, ^{
		watch->exited(watch);
	});
	dispatch_source_set_cancel_handler(watch->source, ^{
		Block_release(watch->exited);
		dispatch_release(watch->source);
		free(watch);
	});
	dispatch_resume(watch->source);
	return watch;
}
