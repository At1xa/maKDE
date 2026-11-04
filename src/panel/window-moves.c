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
notify(AXObserverRef observer, AXUIElementRef element, CFStringRef name,
    void *context)
{
	struct watch *watch = context;
	void (^changed)(void);

	(void)observer;
	(void)element;
	(void)name;
	if (!watch->owner)
		return;
	changed = Block_copy(watch->owner->changed);
	changed();
	Block_release(changed);
}

static void
release(struct watch *watch)
{
	CFRelease(watch->observer);
	CFRelease(watch->application);
	free(watch);
}

static void
cancel(struct watch *watch)
{
	watch->owner = NULL;
	CFRunLoopRemoveSource(CFRunLoopGetMain(),
	    AXObserverGetRunLoopSource(watch->observer),
	    kCFRunLoopCommonModes);
	if (!watch->registering)
		release(watch);
}

struct mak4_window_moves *
mak4_window_moves_create(void (^changed)(void))
{
	struct mak4_window_moves *moves = calloc(1, sizeof(*moves));

	if (!moves)
		abort();
	moves->changed = Block_copy(changed);
	return moves;
}

void
mak4_window_moves_watch(struct mak4_window_moves *moves, pid_t pid)
{
	static dispatch_once_t once;
	static dispatch_queue_t queue;
	struct watch *watch;

	if (!moves || !moves->changed || pid <= 0 || pid == getpid())
		return;
	for (watch = moves->head; watch; watch = watch->next)
		if (watch->pid == pid)
			return;
	watch = calloc(1, sizeof(*watch));
	if (!watch)
		abort();
	if (AXObserverCreate(pid, notify, &watch->observer) !=
	    kAXErrorSuccess ||
	    !watch->observer) {
		free(watch);
		return;
	}
	watch->application = AXUIElementCreateApplication(pid);
	if (!watch->application) {
		CFRelease(watch->observer);
		free(watch);
		return;
	}
	AXUIElementSetMessagingTimeout(watch->application, 0.5);
	watch->owner = moves;
	watch->pid = pid;
	watch->registering = 1;
	watch->next = moves->head;
	moves->head = watch;
	moves->count++;
	CFRunLoopAddSource(CFRunLoopGetMain(),
	    AXObserverGetRunLoopSource(watch->observer),
	    kCFRunLoopCommonModes);
	dispatch_once(&once, ^{
		queue = dispatch_queue_create("org.mak4.panel.window-moves",
		    DISPATCH_QUEUE_SERIAL);
	});
	/* AX registration can wait on a busy app; never block the panel. */
	dispatch_async(queue, ^{
		CFStringRef names[] = {
		    kAXWindowMovedNotification, kAXWindowResizedNotification,
		    kAXWindowCreatedNotification,
		    kAXWindowMiniaturizedNotification,
		    kAXWindowDeminiaturizedNotification,
		    kAXFocusedWindowChangedNotification};
		size_t i;

		for (i = 0; i < sizeof(names) / sizeof(*names); i++)
			AXObserverAddNotification(watch->observer,
			    watch->application, names[i], watch);
		dispatch_async(dispatch_get_main_queue(), ^{
			watch->registering = 0;
			if (!watch->owner)
				release(watch);
		});
	});
}

void
mak4_window_moves_forget(struct mak4_window_moves *moves, pid_t pid)
{
	struct watch **link, *watch;

	if (!moves)
		return;
	for (link = &moves->head; (watch = *link); link = &watch->next) {
		if (watch->pid != pid)
			continue;
		*link = watch->next;
		moves->count--;
		cancel(watch);
		return;
	}
}

size_t
mak4_window_moves_count(const struct mak4_window_moves *moves)
{
	return moves ? moves->count : 0;
}

void
mak4_window_moves_destroy(struct mak4_window_moves *moves)
{
	struct watch *watch, *next;

	if (!moves)
		return;
	for (watch = moves->head; watch; watch = next) {
		next = watch->next;
		cancel(watch);
	}
	Block_release(moves->changed);
	free(moves);
}
