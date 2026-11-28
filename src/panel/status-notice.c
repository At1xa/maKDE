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

static void release(struct mak4_status_notice *n) {
	unsigned rem;
	pthread_mutex_lock(&lock); rem = --n->references; pthread_mutex_unlock(&lock);
	if (!rem) free(n);
}

static void receive(uint32_t type, void *bytes, uint32_t size, void *ctx) {
	struct mak4_status_notice *n;
	(void)bytes; (void)size;
	if (type != 0x335) return;
	pthread_mutex_lock(&lock);
	for (n = notices; n && n->token != (uintptr_t)ctx; n = n->next) ;
	if (!n || n->queued) { pthread_mutex_unlock(&lock); return; }
	n->queued = 1; ++n->references;
	pthread_mutex_unlock(&lock);
	dispatch_async(dispatch_get_main_queue(), ^{
		dispatch_async(dispatch_get_main_queue(), ^{
			void (^cb)(void) = NULL;
			pthread_mutex_lock(&lock); n->queued = 0; pthread_mutex_unlock(&lock);
			if (n->changed) cb = Block_copy(n->changed);
			if (cb) { cb(); Block_release(cb); }
			release(n);
		});
	});
}

struct mak4_status_notice *mak4_status_notice_start(void (^changed)(void)) {
	struct mak4_status_notice *n;
	Register add = dlsym(RTLD_DEFAULT, "SLSRegisterConnectionNotifyProc");
	Register remove = dlsym(RTLD_DEFAULT, "SLSRemoveConnectionNotifyProc");
	uint32_t (*conn)(void) = dlsym(RTLD_DEFAULT, "SLSMainConnectionID");
	if (!changed || !mak4_skylight_build(add) || !mak4_skylight_build(remove) || !mak4_skylight_build(conn) ||
	    !(n = calloc(1, sizeof(*n))))
		return NULL;
	n->references = 1; n->remove = remove; n->connection = conn();
	if (!(n->changed = Block_copy(changed))) { free(n); return NULL; }
	pthread_mutex_lock(&lock);
	if (serial == UINTPTR_MAX) { pthread_mutex_unlock(&lock); Block_release(n->changed); free(n); return NULL; }
	n->token = ++serial; n->next = notices; notices = n;
	pthread_mutex_unlock(&lock);
	if (add(n->connection, receive, 0x335, (void *)n->token)) { mak4_status_notice_stop(n); return NULL; }
	n->registered = 1;
	return n;
}

void mak4_status_notice_stop(struct mak4_status_notice *n) {
	struct mak4_status_notice **e;
	if (!n) return;
	pthread_mutex_lock(&lock);
	for (e = &notices; *e; e = &(*e)->next) if (*e == n) { *e = n->next; break; }
	pthread_mutex_unlock(&lock);
	if (n->registered) n->remove(n->connection, receive, 0x335, (void *)n->token);
	Block_release(n->changed); n->changed = NULL;
	release(n);
}
