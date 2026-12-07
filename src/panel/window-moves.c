#include <ApplicationServices/ApplicationServices.h>
#include <Block.h>
#include <dispatch/dispatch.h>
#include <stdlib.h>
#include <unistd.h>

#include "window-moves.h"

struct watch {
	struct watch *next;
	struct mak4_window_moves *owner;
	AXObserverRef observer;
	AXUIElementRef application;
	pid_t pid;
	int registering;
};

struct mak4_window_moves {
	struct watch *head;
	void (^changed)(void);
	size_t count;
};

static void
fire_changed(struct mak4_window_moves *m)
{
	void (^changed)(void);

	if (!m || !m->changed)
		return;
	changed = Block_copy(m->changed);
	changed();
	Block_release(changed);
}

static void
notify(AXObserverRef obs, AXUIElementRef el, CFStringRef name, void *ctx)
{
	struct watch *w = ctx;

	(void)obs;
	(void)el;
	(void)name;
	if (!w->owner)
		return;
	fire_changed(w->owner);
}

static void
release(struct watch *w)
{
	CFRelease(w->observer);
	CFRelease(w->application);
	free(w);
}

static void
cancel(struct watch *w)
{
	w->owner = NULL;
	CFRunLoopRemoveSource(CFRunLoopGetMain(),
	                      AXObserverGetRunLoopSource(w->observer),
	                      kCFRunLoopCommonModes);
	if (!w->registering)
		release(w);
}

struct mak4_window_moves *
mak4_window_moves_create(void (^changed)(void))
{
	struct mak4_window_moves *m = calloc(1, sizeof(*m));

	if (!m)
		abort();
	m->changed = Block_copy(changed);
	return m;
}

void
mak4_window_moves_watch(struct mak4_window_moves *m, pid_t pid)
{
	struct watch *w;

	if (!m || !m->changed || pid <= 0 || pid == getpid())
		return;
	for (w = m->head; w; w = w->next)
		if (w->pid == pid)
			return;
	if (!(w = calloc(1, sizeof(*w))))
		abort();
	if (AXObserverCreate(pid, notify, &w->observer) != kAXErrorSuccess ||
	    !w->observer) {
		free(w);
		return;
	}
	if (!(w->application = AXUIElementCreateApplication(pid))) {
		CFRelease(w->observer);
		free(w);
		return;
	}
	AXUIElementSetMessagingTimeout(w->application, 0.5);
	w->owner = m;
	w->pid = pid;
	w->registering = 1;
	w->next = m->head;
	m->head = w;
	m->count++;
	CFRunLoopAddSource(CFRunLoopGetMain(),
	                   AXObserverGetRunLoopSource(w->observer),
	                   kCFRunLoopCommonModes);
	dispatch_async(
		dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
		  CFStringRef names[] = { kAXWindowMovedNotification,
		                          kAXWindowResizedNotification,
		                          kAXWindowCreatedNotification,
		                          kAXWindowMiniaturizedNotification,
		                          kAXWindowDeminiaturizedNotification,
		                          kAXUIElementDestroyedNotification };
		  int ok = 1;
		  size_t i;

		  for (i = 0; i < sizeof(names) / sizeof(*names); i++) {
			  AXError err = AXObserverAddNotification(
				  w->observer, w->application, names[i], w);

			  if (err != kAXErrorSuccess &&
			      err != kAXErrorNotificationAlreadyRegistered) {
				  ok = 0;
				  break;
			  }
		  }
		  dispatch_async(dispatch_get_main_queue(), ^{
		    struct mak4_window_moves *owner;
		    struct watch **link;

		    w->registering = 0;
		    if (!w->owner) {
			    release(w);
			    return;
		    }
		    owner = w->owner;
		    if (!ok) {
			    for (link = &owner->head; *link;
				 link = &(*link)->next) {
				    if (*link != w)
					    continue;
				    *link = w->next;
				    owner->count--;
				    break;
			    }
			    cancel(w);
			    return;
		    }
		    fire_changed(owner);
		  });
		});
}

void
mak4_window_moves_forget(struct mak4_window_moves *m, pid_t pid)
{
	struct watch **link, *w;

	if (!m)
		return;
	for (link = &m->head; (w = *link); link = &w->next) {
		if (w->pid != pid)
			continue;
		*link = w->next;
		m->count--;
		cancel(w);
		return;
	}
}

size_t
mak4_window_moves_count(const struct mak4_window_moves *m)
{
	return m ? m->count : 0;
}

void
mak4_window_moves_destroy(struct mak4_window_moves *m)
{
	struct watch *w, *next;

	if (!m)
		return;
	for (w = m->head; w; w = next) {
		next = w->next;
		cancel(w);
	}
	Block_release(m->changed);
	free(m);
}
