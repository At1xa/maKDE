#include <ApplicationServices/ApplicationServices.h>
#include <Block.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <mach-o/loader.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../menubar/skylight-build.h"
#include "status-notice.h"
#include "window-events.h"
#include "window-moves.h"

typedef struct mkd_window_events WindowEvents;
typedef struct mkd_status_notice StatusNotice;
typedef struct mkd_window_moves WindowMoves;
typedef void (*Notify)(uint32_t, void *, uint32_t, void *);
struct window_set {
	uint32_t *ids;
	size_t count, capacity;
};
struct mkd_window_events {
	struct window_set active, scratch;
	size_t registered;
	uintptr_t token;
	unsigned refs;
	int connection, stop, move_pending;
	uint32_t move_type, move_window;
	void (^callback)(uint32_t, uint32_t);
};
struct mkd_status_notice {
	StatusNotice *next;
	uintptr_t token;
	unsigned refs;
	int connection, pending, registered, stopped;
	void (^callback)(void);
};
struct move_observer {
	struct move_observer *next;
	WindowMoves *owner;
	AXObserverRef observer;
	AXUIElementRef app;
	pid_t pid;
	int registering;
};
struct mkd_window_moves {
	struct move_observer *head;
	void (^callback)(void);
	size_t count;
};
enum {
	WINDOW_DESTROYED = MKD_WIN_EVENT_DESTROYED,
	WINDOW_MOVED = MKD_WIN_EVENT_MOVED,
	WINDOW_REFRESH = MKD_WIN_EVENT_REFRESH,
	WINDOW_OFFSCREEN = MKD_WIN_EVENT_OFFSCREEN,
	STATUS_CHANGED = 0x335
};
static const uint32_t event_types[] = { MKD_WIN_EVENT_DESTROYED,
                                        MKD_WIN_EVENT_MOVED,
                                        MKD_WIN_EVENT_REFRESH,
                                        MKD_WIN_EVENT_OFFSCREEN };
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static WindowEvents *current_events;
static StatusNotice *notices;
static uintptr_t serial;
static struct {
	int initialized;
	int (*add)(int, Notify, uint32_t, void *),
		(*rem)(int, Notify, uint32_t, void *);
	int (*req)(int, const uint32_t *, uint32_t);
} sky;
static void
run_callback(void (^callback)(void))
{
	void (^copy)(void) = Block_copy(callback);

	if (copy) {
		copy();
		Block_release(copy);
	}
}

static int
event_connection(int needs_windows)
{
	if (!sky.initialized) {
		sky.initialized = 1;
		sky.add = mkd_skylight_sym("SLSRegisterConnectionNotifyProc");
		sky.rem = mkd_skylight_sym("SLSRemoveConnectionNotifyProc");
		sky.req =
			mkd_skylight_sym("SLSRequestNotificationsForWindows");
	}
	if (!sky.add || !sky.rem || (needs_windows && !sky.req))
		return 0;
	return mkd_skylight_conn();
}

static int
compare_windows(const void *a, const void *b)
{
	uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;

	return (x > y) - (x < y);
}

static int
accepts_event(const WindowEvents *events, uint32_t type, uint32_t window)
{
	const struct window_set *set = &events->active;

	if (events->stop)
		return 0;
	return type == MKD_WIN_EVENT_REFRESH ||
	       (set->count && bsearch(&window, set->ids, set->count,
	                              sizeof(window), compare_windows));
}

static void
release_events(WindowEvents *events)
{
	unsigned refs;

	pthread_mutex_lock(&lock);
	refs = --events->refs;
	pthread_mutex_unlock(&lock);
	if (refs)
		return;
	Block_release(events->callback);
	free(events->active.ids);
	free(events->scratch.ids);
	free(events);
}

static void
receive_event(uint32_t type, void *data, uint32_t size, void *context)
{
	WindowEvents *events;
	uint32_t window;
	int coalesce = type == MKD_WIN_EVENT_MOVED ||
	               type == MKD_WIN_EVENT_DESTROYED ||
	               type == MKD_WIN_EVENT_OFFSCREEN;

	if (!data || size != sizeof(window))
		return;
	memcpy(&window, data, sizeof(window));
	pthread_mutex_lock(&lock);
	events = current_events;
	if (!events || events->token != (uintptr_t)context ||
	    !accepts_event(events, type, window)) {
		pthread_mutex_unlock(&lock);
		return;
	}
	if (coalesce) {
		events->move_type = type;
		events->move_window = window;
		if (events->move_pending) {
			pthread_mutex_unlock(&lock);
			return;
		}
		events->move_pending = 1;
	}
	events->refs++;
	pthread_mutex_unlock(&lock);
	dispatch_async(dispatch_get_main_queue(), ^{
	  uint32_t current = type, identifier = window;

	  if (coalesce) {
		  pthread_mutex_lock(&lock);
		  events->move_pending = 0;
		  current = events->move_type;
		  identifier = events->move_window;
		  pthread_mutex_unlock(&lock);
	  }
	  /* A main-queue subscription change may have withdrawn this ID. */
	  if (accepts_event(events, current, identifier))
		  events->callback(current, identifier);
	  release_events(events);
	});
}

WindowEvents *
mkd_window_events_start(void (^callback)(uint32_t, uint32_t))
{
	WindowEvents *events;
	int connection;

	if (!callback || !(connection = event_connection(1)))
		return NULL;
	events = calloc(1, sizeof(*events));
	if (!events)
		return NULL;
	events->refs = 1;
	events->connection = connection;
	events->callback = Block_copy(callback);
	if (!events->callback) {
		free(events);
		return NULL;
	}
	pthread_mutex_lock(&lock);
	if (current_events || serial == UINTPTR_MAX) {
		pthread_mutex_unlock(&lock);
		release_events(events);
		return NULL;
	}
	events->token = ++serial;
	current_events = events;
	pthread_mutex_unlock(&lock);
	while (events->registered <
	       sizeof(event_types) / sizeof(*event_types)) {
		if (sky.add(connection, receive_event,
		            event_types[events->registered],
		            (void *)events->token)) {
			mkd_window_events_stop(events);
			return NULL;
		}
		events->registered++;
	}
	return events;
}

static int
same_windows(const struct window_set *set, const uint32_t *ids, size_t count)
{
	return set->count == count &&
	       (!count || !memcmp(set->ids, ids, count * sizeof(*ids)));
}

static int
prepare_windows(struct window_set *set, const uint32_t *ids, size_t count)
{
	size_t i, used = 0;

	if (count > set->capacity) {
		uint32_t *grown = realloc(set->ids, count * sizeof(*ids));

		if (!grown)
			return -1;
		set->ids = grown;
		set->capacity = count;
	}
	if (count)
		memcpy(set->ids, ids, count * sizeof(*ids));
	if (count > 1)
		qsort(set->ids, count, sizeof(*ids), compare_windows);
	for (i = 0; i < count; i++) {
		uint32_t window = set->ids[i];

		if (window && (!used || set->ids[used - 1] != window))
			set->ids[used++] = window;
	}
	set->count = used;
	return 0;
}

int
mkd_window_events_watch(WindowEvents *events, const uint32_t *ids,
                         size_t count)
{
	struct window_set previous, *next;

	if (!events || events->stop || (count && !ids) || count > UINT32_MAX ||
	    count > SIZE_MAX / sizeof(*ids))
		return -1;
	next = &events->scratch;
	if (same_windows(&events->active, ids, count) ||
	    (count && same_windows(next, ids, count)))
		return 0;
	if (prepare_windows(next, ids, count) < 0)
		return -1;
	if (same_windows(&events->active, next->ids, next->count)) {
		/* Keep the caller's order for repeated coverage snapshots. */
		memcpy(next->ids, ids, count * sizeof(*ids));
		next->count = count;
		return 0;
	}
	if (sky.req(events->connection, next->count ? next->ids : NULL,
	            (uint32_t)next->count)) {
		next->count = 0;
		return -1;
	}
	/* Publish only the set accepted by the server. */
	pthread_mutex_lock(&lock);
	previous = events->active;
	events->active = *next;
	*next = previous;
	next->count = 0;
	pthread_mutex_unlock(&lock);
	return 1;
}

void
mkd_window_events_stop(WindowEvents *events)
{
	size_t i;

	if (!events || events->stop)
		return;
	pthread_mutex_lock(&lock);
	events->stop = 1;
	if (current_events == events)
		current_events = NULL;
	pthread_mutex_unlock(&lock);
	for (i = 0; i < events->registered; i++)
		sky.rem(events->connection, receive_event, event_types[i],
		        (void *)events->token);
	if (events->active.count)
		sky.req(events->connection, NULL, 0);
	release_events(events);
}

static void
release_notice(StatusNotice *notice)
{
	unsigned refs;

	pthread_mutex_lock(&lock);
	refs = --notice->refs;
	pthread_mutex_unlock(&lock);
	if (!refs)
		free(notice);
}

static void
receive_notice(uint32_t type, void *data, uint32_t size, void *context)
{
	StatusNotice *notice;

	(void)data;
	(void)size;
	if (type != STATUS_CHANGED)
		return;
	pthread_mutex_lock(&lock);
	for (notice = notices; notice && notice->token != (uintptr_t)context;
	     notice = notice->next)
		;
	if (!notice || notice->stopped || notice->pending) {
		pthread_mutex_unlock(&lock);
		return;
	}
	notice->pending = 1;
	notice->refs++;
	pthread_mutex_unlock(&lock);
	dispatch_async(dispatch_get_main_queue(), ^{
	  pthread_mutex_lock(&lock);
	  notice->pending = 0;
	  pthread_mutex_unlock(&lock);
	  /* Stopping in the callback releases the registration's reference. */
	  if (notice->callback)
		  run_callback(notice->callback);
	  release_notice(notice);
	});
}

StatusNotice *
mkd_status_notice_start(void (^callback)(void))
{
	StatusNotice *notice;
	int connection;

	if (!callback || !(connection = event_connection(0)))
		return NULL;
	notice = calloc(1, sizeof(*notice));
	if (!notice)
		return NULL;
	notice->refs = 1;
	notice->connection = connection;
	notice->callback = Block_copy(callback);
	pthread_mutex_lock(&lock);
	if (!notice->callback || serial == UINTPTR_MAX) {
		pthread_mutex_unlock(&lock);
		if (notice->callback)
			Block_release(notice->callback);
		free(notice);
		return NULL;
	}
	notice->token = ++serial;
	notice->next = notices;
	notices = notice;
	pthread_mutex_unlock(&lock);
	if (sky.add(connection, receive_notice, STATUS_CHANGED,
	            (void *)notice->token)) {
		mkd_status_notice_stop(notice);
		return NULL;
	}
	notice->registered = 1;
	return notice;
}

void
mkd_status_notice_stop(StatusNotice *notice)
{
	StatusNotice **link;
	int active = 0;

	if (!notice)
		return;
	pthread_mutex_lock(&lock);
	if (!notice->stopped) {
		notice->stopped = 1;
		active = 1;
		for (link = &notices; *link; link = &(*link)->next) {
			if (*link == notice) {
				*link = notice->next;
				break;
			}
		}
	}
	pthread_mutex_unlock(&lock);
	if (!active)
		return;
	if (notice->registered)
		sky.rem(notice->connection, receive_notice, STATUS_CHANGED,
		        (void *)notice->token);
	Block_release(notice->callback);
	notice->callback = NULL;
	release_notice(notice);
}

static void
free_observer(struct move_observer *watch)
{
	if (watch->observer)
		CFRelease(watch->observer);
	if (watch->app)
		CFRelease(watch->app);
	free(watch);
}

static void
cancel_observer(struct move_observer *watch)
{
	watch->owner = NULL;
	CFRunLoopRemoveSource(CFRunLoopGetMain(),
	                      AXObserverGetRunLoopSource(watch->observer),
	                      kCFRunLoopCommonModes);
	if (!watch->registering)
		free_observer(watch);
}

static void
receive_move(AXObserverRef observer, AXUIElementRef element, CFStringRef name,
             void *context)
{
	struct move_observer *watch = context;

	(void)observer;
	(void)element;
	(void)name;
	if (watch->owner)
		run_callback(watch->owner->callback);
}

WindowMoves *
mkd_window_moves_create(void (^callback)(void))
{
	WindowMoves *moves = calloc(1, sizeof(*moves));

	if (!moves)
		abort();
	moves->callback = Block_copy(callback);
	return moves;
}

size_t
mkd_window_moves_count(const WindowMoves *moves)
{
	return moves ? moves->count : 0;
}

static int
register_moves(struct move_observer *watch)
{
	CFStringRef names[] = { kAXWindowMovedNotification,
	                        kAXWindowResizedNotification,
	                        kAXWindowCreatedNotification,
	                        kAXWindowMiniaturizedNotification,
	                        kAXWindowDeminiaturizedNotification };
	size_t i;

	for (i = 0; i < sizeof(names) / sizeof(*names); i++) {
		AXError error = AXObserverAddNotification(
			watch->observer, watch->app, names[i], watch);

		if (error && error != kAXErrorNotificationAlreadyRegistered)
			return 0;
	}
	return 1;
}

void
mkd_window_moves_watch(WindowMoves *moves, pid_t pid)
{
	struct move_observer *watch;

	if (!moves || !moves->callback || pid <= 0 || pid == getpid())
		return;
	for (watch = moves->head; watch; watch = watch->next)
		if (watch->pid == pid)
			return;
	watch = calloc(1, sizeof(*watch));
	if (!watch)
		abort();
	if (AXObserverCreate(pid, receive_move, &watch->observer) ||
	    !watch->observer ||
	    !(watch->app = AXUIElementCreateApplication(pid))) {
		free_observer(watch);
		return;
	}
	AXUIElementSetMessagingTimeout(watch->app, 0.5);
	watch->owner = moves;
	watch->pid = pid;
	watch->registering = 1;
	watch->next = moves->head;
	moves->head = watch;
	moves->count++;
	CFRunLoopAddSource(CFRunLoopGetMain(),
	                   AXObserverGetRunLoopSource(watch->observer),
	                   kCFRunLoopCommonModes);
	/* Registration can block on the app. Cancellation leaves cleanup to
	 * this reply. */
	dispatch_async(
		dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
		  int ok = register_moves(watch);

		  dispatch_async(dispatch_get_main_queue(), ^{
		    watch->registering = 0;
		    if (!watch->owner)
			    free_observer(watch);
		    else if (!ok)
			    mkd_window_moves_forget(watch->owner, watch->pid);
		    else
			    run_callback(watch->owner->callback);
		  });
		});
}

void
mkd_window_moves_forget(WindowMoves *moves, pid_t pid)
{
	struct move_observer **link, *watch;

	if (!moves)
		return;
	for (link = &moves->head; (watch = *link); link = &watch->next) {
		if (watch->pid != pid)
			continue;
		*link = watch->next;
		moves->count--;
		cancel_observer(watch);
		return;
	}
}

void
mkd_window_moves_destroy(WindowMoves *moves)
{
	struct move_observer *watch;

	if (!moves)
		return;
	while ((watch = moves->head)) {
		moves->head = watch->next;
		cancel_observer(watch);
	}
	Block_release(moves->callback);
	free(moves);
}
