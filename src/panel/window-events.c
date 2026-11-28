#include <Block.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <mach-o/loader.h>
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "../menubar/skylight-build.h"
#include "window-events.h"

typedef void (*Notice)(uint32_t, void *, uint32_t, void *);
typedef int (*Register)(uint32_t, Notice, uint32_t, void *);
typedef int (*Request)(uint32_t, const uint32_t *, uint32_t);

struct mak4_window_events {
	Register remove;
	Request request;
	uint32_t connection, *ids, *scratch;
	size_t count, capacity, scratch_capacity, registrations;
	uintptr_t token;
	unsigned references;
	int stopped, subscribed;
	void (^changed)(uint32_t, uint32_t);
};

static const uint32_t types[] = {0x324, 0x326, 0x32b, 0x330};
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static struct mak4_window_events *current;
static uintptr_t serial;

static int compare(const void *a, const void *b) {
	uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
	return (x > y) - (x < y);
}

static void release(struct mak4_window_events *ev) {
	int last;
	pthread_mutex_lock(&lock);
	last = !--ev->references;
	pthread_mutex_unlock(&lock);
	if (!last) return;
	Block_release(ev->changed); free(ev->ids); free(ev->scratch); free(ev);
}

static void receive(uint32_t type, void *bytes, uint32_t size, void *ctx) {
	struct mak4_window_events *ev;
	uint32_t win;
	if (!bytes || size != sizeof(win)) return;
	memcpy(&win, bytes, sizeof(win));
	pthread_mutex_lock(&lock);
	ev = current;
	if (!ev || ev->token != (uintptr_t)ctx) { pthread_mutex_unlock(&lock); return; }
	++ev->references;
	pthread_mutex_unlock(&lock);
	dispatch_async(dispatch_get_main_queue(), ^{
		if (!ev->stopped && (type == 0x32b || (ev->count && bsearch(&win, ev->ids, ev->count, sizeof(win), compare))))
			ev->changed(type, win);
		release(ev);
	});
}

struct mak4_window_events *mak4_window_events_start(void (^changed)(uint32_t, uint32_t)) {
	Register add, remove;
	Request request;
	uint32_t (*conn)(void);
	struct mak4_window_events *ev;
	if (!changed) return NULL;
	add = dlsym(RTLD_DEFAULT, "SLSRegisterConnectionNotifyProc");
	remove = dlsym(RTLD_DEFAULT, "SLSRemoveConnectionNotifyProc");
	request = dlsym(RTLD_DEFAULT, "SLSRequestNotificationsForWindows");
	conn = dlsym(RTLD_DEFAULT, "SLSMainConnectionID");
	if (!mak4_skylight_build(add) || !mak4_skylight_build(remove) || !mak4_skylight_build(request) ||
	    !mak4_skylight_build(conn) || !(ev = calloc(1, sizeof(*ev))))
		return NULL;
	ev->references = 1; ev->remove = remove; ev->request = request;
	ev->connection = conn(); ev->changed = Block_copy(changed);
	pthread_mutex_lock(&lock);
	if (current || serial == UINTPTR_MAX) { pthread_mutex_unlock(&lock); release(ev); return NULL; }
	ev->token = ++serial; current = ev;
	pthread_mutex_unlock(&lock);
	for (size_t i = 0; i < sizeof(types) / sizeof(*types); i++) {
		if (add(ev->connection, receive, types[i], (void *)ev->token)) { mak4_window_events_stop(ev); return NULL; }
		++ev->registrations;
	}
	return ev;
}

int mak4_window_events_watch(struct mak4_window_events *ev, const uint32_t *ids, size_t count) {
	uint32_t *scratch;
	size_t i, unique = 0, cap;
	if (!ev || ev->stopped || (count && !ids) || count > UINT32_MAX || count > SIZE_MAX / sizeof(*ids)) return -1;
	if (count > ev->scratch_capacity) {
		if (!(scratch = realloc(ev->scratch, count * sizeof(*scratch)))) return -1;
		ev->scratch = scratch; ev->scratch_capacity = count;
	}
	if (count) { memcpy(ev->scratch, ids, count * sizeof(*ids)); qsort(ev->scratch, count, sizeof(*ids), compare); }
	for (i = 0; i < count; i++)
		if (ev->scratch[i] && (!unique || ev->scratch[i] != ev->scratch[unique - 1]))
			ev->scratch[unique++] = ev->scratch[i];
	if (unique == ev->count && (!unique || !memcmp(ev->ids, ev->scratch, unique * sizeof(*ids)))) return 0;
	if (ev->request(ev->connection, unique ? ev->scratch : NULL, (uint32_t)unique)) return -1;
	ev->subscribed = 1;
	scratch = ev->ids; cap = ev->capacity;
	ev->ids = ev->scratch; ev->capacity = ev->scratch_capacity; ev->count = unique;
	ev->scratch = scratch; ev->scratch_capacity = cap;
	return 1;
}

void mak4_window_events_stop(struct mak4_window_events *ev) {
	if (!ev || ev->stopped) return;
	ev->stopped = 1;
	pthread_mutex_lock(&lock);
	if (current == ev) current = NULL;
	pthread_mutex_unlock(&lock);
	for (size_t i = 0; i < ev->registrations; i++) ev->remove(ev->connection, receive, types[i], (void *)ev->token);
	if (ev->subscribed) ev->request(ev->connection, NULL, 0);
	release(ev);
}
