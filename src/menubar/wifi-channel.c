#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "wifi-channel.h"

struct mak4_wifi_channel {
	pthread_mutex_t lock;
	char *name;
	uint32_t session, read_session;
	int level, pending, queued;
};

#define LOCKED(c, body) do { pthread_mutex_lock(&(c)->lock); { body; } pthread_mutex_unlock(&(c)->lock); } while (0)
static int active_session(const struct mak4_wifi_channel *c, uint32_t s) { return s && !(s % 2) && s == c->session; }

struct mak4_wifi_channel *mak4_wifi_channel_create(void) {
	struct mak4_wifi_channel *c = calloc(1, sizeof(*c));
	if (!c || pthread_mutex_init(&c->lock, NULL)) abort();
	return c;
}

void mak4_wifi_channel_destroy(struct mak4_wifi_channel *c) {
	if (!c) return;
	pthread_mutex_destroy(&c->lock); free(c->name); free(c);
}

uint32_t mak4_wifi_channel_start(struct mak4_wifi_channel *c) {
	uint32_t s;
	LOCKED(c, c->pending = 0; c->read_session = 0; c->session += c->session % 2 ? 1 : 2;
	    if (!c->session) c->session = 2; s = c->session);
	return s;
}

void mak4_wifi_channel_stop(struct mak4_wifi_channel *c) {
	LOCKED(c, if (c->session && !(c->session % 2)) c->session++; c->pending = 0);
}

uint32_t mak4_wifi_channel_session(struct mak4_wifi_channel *c) {
	uint32_t s; LOCKED(c, s = c->session); return s;
}

void mak4_wifi_channel_follow(struct mak4_wifi_channel *c, const char *name) {
	char *copy = strdup(name);
	if (!copy) abort();
	LOCKED(c, free(c->name); c->name = copy; c->pending = 0);
}

void mak4_wifi_channel_clear(struct mak4_wifi_channel *c) { LOCKED(c, c->pending = 0); }
void mak4_wifi_channel_rearm(struct mak4_wifi_channel *c) { LOCKED(c, c->queued = 0); }

int mak4_wifi_channel_post(struct mak4_wifi_channel *c, uint32_t session, const char *name, int level) {
	int schedule = 0;
	LOCKED(c, if (active_session(c, session) && c->name && *c->name && (!name || !strcmp(c->name, name))) {
		c->level = level; c->pending = 1; schedule = !c->queued; c->queued = 1;
	});
	return schedule;
}

int mak4_wifi_channel_take(struct mak4_wifi_channel *c, int *level) {
	int ok;
	LOCKED(c, ok = c->pending && active_session(c, c->session); if (ok) *level = c->level; c->pending = 0);
	return ok;
}

int mak4_wifi_channel_request_read(struct mak4_wifi_channel *c, uint32_t session) {
	int s; LOCKED(c, s = active_session(c, session) && session != c->read_session; if (s) c->read_session = session); return s;
}

int mak4_wifi_channel_begin_read(struct mak4_wifi_channel *c, uint32_t session) {
	int cur; LOCKED(c, if (c->read_session == session) c->read_session = 0; cur = active_session(c, session)); return cur;
}
