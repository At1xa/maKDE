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

void mak4_owner_watch_stop(struct mak4_owner_watch *w) {
	if (w && !w->cancelled) { w->cancelled = 1; dispatch_source_cancel(w->source); }
}

struct mak4_owner_watch *mak4_owner_watch_update(struct mak4_owner_watch *old, pid_t pid, void (^exited)(const struct mak4_owner_watch *)) {
	struct mak4_owner_watch *w;
	uint64_t birth;
	if (pid <= 0 || !exited) { mak4_owner_watch_stop(old); return NULL; }
	birth = mak4_status_owner_birth(pid);
	if (old && !old->cancelled && old->pid == pid && birth && old->birth == birth) return old;
	mak4_owner_watch_stop(old);
	if (!(w = calloc(1, sizeof(*w)))) return NULL;
	if (!(w->source = dispatch_source_create(DISPATCH_SOURCE_TYPE_PROC, (uintptr_t)pid, DISPATCH_PROC_EXIT, dispatch_get_main_queue()))) {
		free(w); return NULL;
	}
	if (!(w->exited = Block_copy(exited))) {
		dispatch_source_cancel(w->source); dispatch_resume(w->source); dispatch_release(w->source); free(w); return NULL;
	}
	w->pid = pid; w->birth = birth;
	dispatch_source_set_event_handler(w->source, ^{ w->exited(w); });
	dispatch_source_set_cancel_handler(w->source, ^{ Block_release(w->exited); dispatch_release(w->source); free(w); });
	dispatch_resume(w->source);
	return w;
}
