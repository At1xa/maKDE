#include <Block.h>
#include <dispatch/dispatch.h>
#include <pthread.h>
#include <stdlib.h>

#include "status-notice.h"

struct mak4_status_notice {
	pthread_mutex_t lock;
	unsigned references;
	void (^changed)(void);
	int queued;
};

static void
release(struct mak4_status_notice *notice)
{
	unsigned remaining;

	pthread_mutex_lock(&notice->lock);
	remaining = --notice->references;
	pthread_mutex_unlock(&notice->lock);
	if (!remaining) {
		pthread_mutex_destroy(&notice->lock);
		free(notice);
	}
}

struct mak4_status_notice *
mak4_status_notice_create(void (^changed)(void))
{
	struct mak4_status_notice *notice;

	if (!changed || !(notice = calloc(1, sizeof(*notice))))
		return NULL;
	if (pthread_mutex_init(&notice->lock, NULL)) {
		free(notice);
		return NULL;
	}
	notice->references = 1;
	notice->changed = Block_copy(changed);
	if (!notice->changed) {
		pthread_mutex_destroy(&notice->lock);
		free(notice);
		return NULL;
	}
	return notice;
}

void
mak4_status_notice_receive(unsigned type, void *bytes, unsigned size,
    void *context)
{
	struct mak4_status_notice *notice = context;

	(void)type;
	(void)bytes;
	(void)size;
	pthread_mutex_lock(&notice->lock);
	if (notice->queued) {
		pthread_mutex_unlock(&notice->lock);
		return;
	}
	notice->queued = 1;
	++notice->references;
	pthread_mutex_unlock(&notice->lock);

	/* Two queue turns let an already queued stop cancel delivery. */
	dispatch_async(dispatch_get_main_queue(), ^{
		dispatch_async(dispatch_get_main_queue(), ^{
			void (^changed)(void) = NULL;

			pthread_mutex_lock(&notice->lock);
			notice->queued = 0;
			pthread_mutex_unlock(&notice->lock);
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

void
mak4_status_notice_stop(struct mak4_status_notice *notice)
{
	if (!notice)
		return;
	Block_release(notice->changed);
	notice->changed = NULL;
	release(notice);
}
