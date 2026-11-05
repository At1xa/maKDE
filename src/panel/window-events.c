/* SkyLight 995bcbdd56563d16bfa10ab357c2a13e:
 * SLSRequestNotificationsForWindows at 0x185cc2830 replaces one connection's
 * window list. CGXPostWindowNotification at 0x185e191a4 sends a uint32 ID.
 */
#include <Block.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <mach-o/loader.h>
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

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

static int
admitted(void *symbol)
{
	const uint8_t uuid[] = {0x99, 0x5b, 0xcb, 0xdd, 0x56, 0x56,
	    0x3d, 0x16, 0xbf, 0xa1, 0x0a, 0xb3, 0x57, 0xc2, 0xa1, 0x3e};
	const struct mach_header_64 *header;
	const struct load_command *command;
	const char *end;
	Dl_info image;
	uint32_t i;

	if (!symbol || !dladdr(symbol, &image))
		return 0;
	header = image.dli_fbase;
	if (!header || header->magic != MH_MAGIC_64)
		return 0;
	command = (const void *)(header + 1);
	end = (const char *)command + header->sizeofcmds;
	for (i = 0; i < header->ncmds; i++) {
		if ((const char *)(command + 1) > end ||
		    command->cmdsize < sizeof(*command) ||
		    command->cmdsize > (size_t)(end - (const char *)command))
			return 0;
		if (command->cmd == LC_UUID &&
		    command->cmdsize >= sizeof(struct uuid_command))
			return !memcmp(
			    ((const struct uuid_command *)command)->uuid,
			    uuid, sizeof(uuid));
		command = (const void *)((const char *)command +
		    command->cmdsize);
	}
	return 0;
}

static int
compare(const void *a, const void *b)
{
	uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;

	return (x > y) - (x < y);
}

static void
release(struct mak4_window_events *events)
{
	int last;

	pthread_mutex_lock(&lock);
	last = !--events->references;
	pthread_mutex_unlock(&lock);
	if (!last)
		return;
	Block_release(events->changed);
	free(events->ids);
	free(events->scratch);
	free(events);
}

static void
receive(uint32_t type, void *bytes, uint32_t size, void *context)
{
	struct mak4_window_events *events;
	uint32_t window;

	if (!bytes || size != sizeof(window))
		return;
	memcpy(&window, bytes, sizeof(window));
	/* Resolve the token before accessing a possibly retired owner. */
	pthread_mutex_lock(&lock);
	events = current;
	if (!events || events->token != (uintptr_t)context) {
		pthread_mutex_unlock(&lock);
		return;
	}
	++events->references;
	pthread_mutex_unlock(&lock);
	dispatch_async(dispatch_get_main_queue(), ^{
		if (!events->stopped && (type == 0x32b || (events->count &&
		    bsearch(&window, events->ids, events->count,
		    sizeof(window), compare))))
			events->changed(type, window);
		release(events);
	});
}

struct mak4_window_events *
mak4_window_events_start(void (^changed)(uint32_t, uint32_t))
{
	Register add, remove;
	Request request;
	uint32_t (*connection)(void);
	struct mak4_window_events *events;
	size_t i;

	if (!changed)
		return NULL;
	add = dlsym(RTLD_DEFAULT, "SLSRegisterConnectionNotifyProc");
	remove = dlsym(RTLD_DEFAULT, "SLSRemoveConnectionNotifyProc");
	request = dlsym(RTLD_DEFAULT, "SLSRequestNotificationsForWindows");
	connection = dlsym(RTLD_DEFAULT, "SLSMainConnectionID");
	if (!admitted(add) || !admitted(remove) || !admitted(request) ||
	    !admitted(connection))
		return NULL;
	events = calloc(1, sizeof(*events));
	if (!events)
		return NULL;
	events->references = 1;
	events->remove = remove;
	events->request = request;
	events->connection = connection();
	events->changed = Block_copy(changed);
	pthread_mutex_lock(&lock);
	if (current || serial == UINTPTR_MAX) {
		pthread_mutex_unlock(&lock);
		release(events);
		return NULL;
	}
	events->token = ++serial;
	current = events;
	pthread_mutex_unlock(&lock);
	for (i = 0; i < sizeof(types) / sizeof(*types); i++) {
		if (add(events->connection, receive, types[i],
		    (void *)events->token)) {
			mak4_window_events_stop(events);
			return NULL;
		}
		++events->registrations;
	}
	return events;
}

int
mak4_window_events_watch(struct mak4_window_events *events,
    const uint32_t *ids, size_t count)
{
	uint32_t *scratch;
	size_t i, unique = 0, capacity;

	if (!events || events->stopped || (count && !ids) ||
	    count > UINT32_MAX || count > SIZE_MAX / sizeof(*ids))
		return -1;
	if (count > events->scratch_capacity) {
		scratch = realloc(events->scratch, count * sizeof(*scratch));
		if (!scratch)
			return -1;
		events->scratch = scratch;
		events->scratch_capacity = count;
	}
	if (count) {
		memcpy(events->scratch, ids, count * sizeof(*ids));
		qsort(events->scratch, count, sizeof(*ids), compare);
	}
	for (i = 0; i < count; i++)
		if (events->scratch[i] && (!unique ||
		    events->scratch[i] != events->scratch[unique - 1]))
			events->scratch[unique++] = events->scratch[i];
	if (unique == events->count && (!unique ||
	    !memcmp(events->ids, events->scratch, unique * sizeof(*ids))))
		return 0;
	if (events->request(events->connection,
	    unique ? events->scratch : NULL, (uint32_t)unique))
		return -1;
	events->subscribed = 1;
	scratch = events->ids;
	capacity = events->capacity;
	events->ids = events->scratch;
	events->capacity = events->scratch_capacity;
	events->count = unique;
	events->scratch = scratch;
	events->scratch_capacity = capacity;
	return 1;
}

void
mak4_window_events_stop(struct mak4_window_events *events)
{
	size_t i;

	if (!events || events->stopped)
		return;
	events->stopped = 1;
	pthread_mutex_lock(&lock);
	if (current == events)
		current = NULL;
	pthread_mutex_unlock(&lock);
	for (i = 0; i < events->registrations; i++)
		events->remove(events->connection, receive, types[i],
		    (void *)events->token);
	if (events->subscribed)
		events->request(events->connection, NULL, 0);
	release(events);
}
