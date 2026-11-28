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
struct mak4_window_moves { struct watch *head; void (^changed)(void); size_t count; };

static void notify(AXObserverRef obs, AXUIElementRef el, CFStringRef name, void *ctx) {
	struct watch *w = ctx;
	void (^changed)(void);
	(void)obs; (void)el; (void)name;
	if (!w->owner) return;
	changed = Block_copy(w->owner->changed);
	changed();
	Block_release(changed);
}

static void release(struct watch *w) { CFRelease(w->observer); CFRelease(w->application); free(w); }

static void cancel(struct watch *w) {
	w->owner = NULL;
	CFRunLoopRemoveSource(CFRunLoopGetMain(), AXObserverGetRunLoopSource(w->observer), kCFRunLoopCommonModes);
	if (!w->registering) release(w);
}

struct mak4_window_moves *mak4_window_moves_create(void (^changed)(void)) {
	struct mak4_window_moves *m = calloc(1, sizeof(*m));
	if (!m) abort();
	m->changed = Block_copy(changed);
	return m;
}

void mak4_window_moves_watch(struct mak4_window_moves *m, pid_t pid) {
	static dispatch_once_t once;
	static dispatch_queue_t queue;
	struct watch *w;

	if (!m || !m->changed || pid <= 0 || pid == getpid()) return;
	for (w = m->head; w; w = w->next) if (w->pid == pid) return;
	if (!(w = calloc(1, sizeof(*w)))) abort();
	if (AXObserverCreate(pid, notify, &w->observer) != kAXErrorSuccess || !w->observer) { free(w); return; }
	if (!(w->application = AXUIElementCreateApplication(pid))) { CFRelease(w->observer); free(w); return; }
	AXUIElementSetMessagingTimeout(w->application, 0.5);
	w->owner = m; w->pid = pid; w->registering = 1; w->next = m->head; m->head = w; m->count++;
	CFRunLoopAddSource(CFRunLoopGetMain(), AXObserverGetRunLoopSource(w->observer), kCFRunLoopCommonModes);
	dispatch_once(&once, ^{ queue = dispatch_queue_create("org.mak4.panel.window-moves", DISPATCH_QUEUE_SERIAL); });
	dispatch_async(queue, ^{
		CFStringRef names[] = {
			kAXWindowMovedNotification, kAXWindowResizedNotification, kAXWindowCreatedNotification,
			kAXWindowMiniaturizedNotification, kAXWindowDeminiaturizedNotification, kAXUIElementDestroyedNotification
		};
		for (size_t i = 0; i < sizeof(names) / sizeof(*names); i++)
			AXObserverAddNotification(w->observer, w->application, names[i], w);
		dispatch_async(dispatch_get_main_queue(), ^{ w->registering = 0; if (!w->owner) release(w); });
	});
}

void mak4_window_moves_forget(struct mak4_window_moves *m, pid_t pid) {
	struct watch **link, *w;
	if (!m) return;
	for (link = &m->head; (w = *link); link = &w->next) {
		if (w->pid != pid) continue;
		*link = w->next; m->count--; cancel(w); return;
	}
}

size_t mak4_window_moves_count(const struct mak4_window_moves *m) { return m ? m->count : 0; }

void mak4_window_moves_destroy(struct mak4_window_moves *m) {
	if (!m) return;
	for (struct watch *w = m->head, *next; w; w = next) { next = w->next; cancel(w); }
	Block_release(m->changed);
	free(m);
}
