#include <CoreFoundation/CoreFoundation.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdint.h>
#include <sys/types.h>

#include "../objc.h"
#include "task-model.h"

extern id NSWorkspaceDidActivateApplicationNotification;
extern id NSWorkspaceDidDeactivateApplicationNotification;

struct prepare_ctx {
	struct mak4_task_model_state *state;
	id source;
	id *result;
	id prev;
	unsigned long rev;
	int ok;
};

void
mak4_task_model_changed(struct mak4_task_model_state *state)
{
	++state->generation;
	state->structural = 1;
}

void
mak4_task_model_notice(struct mak4_task_model_state *state, id name)
{
	if (!name) {
		mak4_task_model_changed(state);
		return;
	}
	if (!MSG1(BOOL, name, "isEqual:", id,
	          NSWorkspaceDidActivateApplicationNotification) &&
	    !MSG1(BOOL, name, "isEqual:", id,
	          NSWorkspaceDidDeactivateApplicationNotification))
		mak4_task_model_changed(state);
}

static int
known_application(id items, id app)
{
	id pid, url, std, path, item, pids, ustr, u, us, up;
	unsigned long i, n;

	pid = MSG1(id, CLS("NSNumber"), "numberWithInt:", int,
	           MSG(pid_t, app, "processIdentifier"));
	url = MSG(id, app, "bundleURL");
	std = url ? MSG(id, url, "URLByStandardizingPath") : nil;
	path = std ? MSG(id, std, "path") : nil;
	if (!path)
		return 0;
	n = mak4_count(items);
	for (i = 0; i < n; i++) {
		item = mak4_at(items, i);
		pids = mak4_get(item, "pids");
		if (!pids || !MSG1(BOOL, pids, "containsObject:", id, pid))
			continue;
		ustr = mak4_get(item, "url");
		u = MSG1(id, CLS("NSURL"), "URLWithString:", id,
		         ustr ? ustr : (id)CFSTR(""));
		us = u ? MSG(id, u, "URLByStandardizingPath") : nil;
		up = us ? MSG(id, us, "path") : nil;
		return up && MSG1(BOOL, up, "isEqual:", id, path);
	}
	return 0;
}

static id
select_application(id items, pid_t active)
{
	id next = nil, pid, item, pids, copy, res;
	unsigned long i, n;
	int sel;

	pid = MSG1(id, CLS("NSNumber"), "numberWithInt:", int, active);
	n = mak4_count(items);
	for (i = 0; i < n; i++) {
		item = mak4_at(items, i);
		pids = mak4_get(item, "pids");
		sel = active > 0 && pids &&
		      MSG1(BOOL, pids, "containsObject:", id, pid);
		if (mak4_flag(mak4_get(item, "active")) != sel) {
			if (!next)
				next = MSG(id, items, "mutableCopy");
			copy = MSG(id, item, "mutableCopy");
			mak4_put(copy, "active", mak4_boolean(sel));
			MSG2(void, next,
			     "replaceObjectAtIndex:withObject:", unsigned long,
			     i, id, copy);
			CFRelease(copy);
		}
	}
	if (!next)
		return items;
	res = MSG(id, next, "copy");
	CFRelease(next);
	return MSG(id, res, "autorelease");
}

static void
prepare_work(void *arg)
{
	struct prepare_ctx *c = arg;
	struct mak4_task_model_state *s = c->state;
	id src = c->source, app, next;
	uint64_t gen;
	pid_t active = 0;
	int structural;

	if (!s->structural) {
		app = MSG(id, src, "activeApplication");
		if (app && MSG(long, app, "activationPolicy") == 0) {
			if (!known_application(c->prev, app))
				mak4_task_model_changed(s);
			active = MSG(pid_t, app, "processIdentifier");
		}
	}
	structural = s->structural;
	gen = s->generation;
	next = structural ? MSG(id, src, "snapshot") :
	                    select_application(c->prev, active);
	if (!next || MSG(unsigned long, src, "revision") != c->rev)
		return;
	if (s->generation == gen)
		s->structural = 0;
	if (next == c->prev ||
	    (structural && MSG1(BOOL, next, "isEqual:", id, c->prev)))
		return;
	*c->result = next;
	c->ok = 1;
}

int
mak4_task_model_prepare(struct mak4_task_model_state *state, id source,
                        id *next)
{
	struct prepare_ctx ctx;

	ctx.state = state;
	ctx.source = source;
	ctx.result = next;
	ctx.prev = MSG(id, source, "items");
	ctx.rev = MSG(unsigned long, source, "revision");
	ctx.ok = 0;
	if (mak4_try(prepare_work, &ctx)) {
		mak4_task_model_changed(state);
		return 0;
	}
	return ctx.ok;
}
