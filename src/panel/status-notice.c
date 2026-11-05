/* SkyLight 995bcbdd56563d16bfa10ab357c2a13e: ResortStatusBarItems
 * (0x185e9b0d0) and RemoveCondemnedStatusItems (0x185e9b4b8) post 0x335.
 * Neither notification requires a native menu output window.
 */
#include <Block.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <mach-o/loader.h>
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "../menubar/skylight-build.h"
#include "status-notice.h"

typedef void (*Notice)(uint32_t, void *, uint32_t, void *);
typedef int (*Register)(uint32_t, Notice, uint32_t, void *);

struct mak4_status_notice {
	struct mak4_status_notice *next;
	Register remove;
	uint32_t connection;
	uintptr_t token;
	unsigned references;
	void (^changed)(void);
	int queued, registered;
};

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static struct mak4_status_notice *notices;
static uintptr_t serial;

static void
release(struct mak4_status_notice *notice)
{
	unsigned remaining;

	pthread_mutex_lock(&lock);
	remaining = --notice->references;
	pthread_mutex_unlock(&lock);
	if (!remaining)
		free(notice);
}

static void
receive(uint32_t type, void *bytes, uint32_t size, void *context)
{
	struct mak4_status_notice *notice;

	(void)bytes;
	(void)size;
	if (type != 0x335)
		return;
	/* A native callback can arrive after its context has been retired. */
	pthread_mutex_lock(&lock);
	for (notice = notices; notice; notice = notice->next)
		if (notice->token == (uintptr_t)context)
			break;
	if (!notice || notice->queued) {
		pthread_mutex_unlock(&lock);
		return;
	}
	notice->queued = 1;
	++notice->references;
	pthread_mutex_unlock(&lock);

	/* Two queue turns let an already queued stop cancel delivery. */
	dispatch_async(dispatch_get_main_queue(), ^{
		dispatch_async(dispatch_get_main_queue(), ^{
			void (^changed)(void) = NULL;

			pthread_mutex_lock(&lock);
			notice->queued = 0;
			pthread_mutex_unlock(&lock);
			if (notice->changed)
				changed = Block_copy(notice->changed);
			if (changed) {
				changed();
				Block_release(changed);
			}
			release(notice);
		});
	});
}

struct mak4_status_notice *
mak4_status_notice_start(void (^changed)(void))
{
	struct mak4_status_notice *notice;
	Register add, remove;
	uint32_t (*connection)(void);

	if (!changed)
		return NULL;
	add = dlsym(RTLD_DEFAULT, "SLSRegisterConnectionNotifyProc");
	remove = dlsym(RTLD_DEFAULT, "SLSRemoveConnectionNotifyProc");
	connection = dlsym(RTLD_DEFAULT, "SLSMainConnectionID");
	if (!mak4_skylight_build(add) || !mak4_skylight_build(remove) ||
	    !mak4_skylight_build(connection))
		return NULL;
	if (!(notice = calloc(1, sizeof(*notice))))
		return NULL;
	notice->references = 1;
	notice->remove = remove;
	notice->connection = connection();
	notice->changed = Block_copy(changed);
	if (!notice->changed) {
		free(notice);
		return NULL;
	}
	pthread_mutex_lock(&lock);
	if (serial == UINTPTR_MAX) {
		pthread_mutex_unlock(&lock);
		Block_release(notice->changed);
		free(notice);
		return NULL;
	}
	notice->token = ++serial;
	notice->next = notices;
	notices = notice;
	pthread_mutex_unlock(&lock);
	if (add(notice->connection, receive, 0x335, (void *)notice->token)) {
		mak4_status_notice_stop(notice);
		return NULL;
	}
	notice->registered = 1;
	return notice;
}

void
mak4_status_notice_stop(struct mak4_status_notice *notice)
{
	struct mak4_status_notice **entry;

	if (!notice)
		return;
	pthread_mutex_lock(&lock);
	for (entry = &notices; *entry; entry = &(*entry)->next)
		if (*entry == notice) {
			*entry = notice->next;
			break;
		}
	pthread_mutex_unlock(&lock);
	if (notice->registered)
		notice->remove(notice->connection, receive, 0x335,
		    (void *)notice->token);
	Block_release(notice->changed);
	notice->changed = NULL;
	release(notice);
}
