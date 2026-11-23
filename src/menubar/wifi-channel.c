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

static int active_session(const struct mak4_wifi_channel *c, uint32_t s) { return s && !(s % 2) && s == c->session; }

struct mak4_wifi_channel *
mak4_wifi_channel_create(void)
{
	struct mak4_wifi_channel *c = calloc(1, sizeof(*c));

	if (!c || pthread_mutex_init(&c->lock, NULL))
		abort();
	return c;
}

void
mak4_wifi_channel_destroy(struct mak4_wifi_channel *c)
{
	pthread_mutex_destroy(&c->lock);
	free(c->name);
	free(c);
}

uint32_t
mak4_wifi_channel_start(struct mak4_wifi_channel *c)
{
	uint32_t session;

	pthread_mutex_lock(&c->lock);
	c->pending = 0;
	c->read_session = 0;
	c->session += c->session % 2 ? 1 : 2;
	if (!c->session)
		c->session = 2;
	session = c->session;
	pthread_mutex_unlock(&c->lock);
	return session;
}

void
mak4_wifi_channel_stop(struct mak4_wifi_channel *c)
{
	pthread_mutex_lock(&c->lock);
	if (c->session && !(c->session % 2))
		c->session++;
	c->pending = 0;
	pthread_mutex_unlock(&c->lock);
}

uint32_t
mak4_wifi_channel_session(struct mak4_wifi_channel *c)
{
	uint32_t session;

	pthread_mutex_lock(&c->lock);
	session = c->session;
	pthread_mutex_unlock(&c->lock);
	return session;
}

void
mak4_wifi_channel_follow(struct mak4_wifi_channel *c, const char *name)
{
	char *copy = strdup(name);

	if (!copy)
		abort();
	pthread_mutex_lock(&c->lock);
	free(c->name);
	c->name = copy;
	c->pending = 0;
	pthread_mutex_unlock(&c->lock);
}

void
mak4_wifi_channel_clear(struct mak4_wifi_channel *c)
{
	pthread_mutex_lock(&c->lock);
	c->pending = 0;
	pthread_mutex_unlock(&c->lock);
}

int
mak4_wifi_channel_post(struct mak4_wifi_channel *c, uint32_t session,
    const char *name, int level)
{
	int schedule = 0;

	pthread_mutex_lock(&c->lock);
	if (active_session(c, session) && c->name && *c->name &&
	    (!name || !strcmp(c->name, name))) {
		c->level = level;
		c->pending = 1;
		schedule = !c->queued;
		c->queued = 1;
	}
	pthread_mutex_unlock(&c->lock);
	return schedule;
}

void
mak4_wifi_channel_rearm(struct mak4_wifi_channel *c)
{
	pthread_mutex_lock(&c->lock);
	c->queued = 0;
	pthread_mutex_unlock(&c->lock);
}

int
mak4_wifi_channel_take(struct mak4_wifi_channel *c, int *level)
{
	int available;

	pthread_mutex_lock(&c->lock);
	available = c->pending && active_session(c, c->session);
	if (available)
		*level = c->level;
	c->pending = 0;
	pthread_mutex_unlock(&c->lock);
	return available;
}

int
mak4_wifi_channel_request_read(struct mak4_wifi_channel *c, uint32_t session)
{
	int schedule;

	pthread_mutex_lock(&c->lock);
	schedule = active_session(c, session) && session != c->read_session;
	if (schedule)
		c->read_session = session;
	pthread_mutex_unlock(&c->lock);
	return schedule;
}

int
mak4_wifi_channel_begin_read(struct mak4_wifi_channel *c, uint32_t session)
{
	int current;

	pthread_mutex_lock(&c->lock);
	if (c->read_session == session)
		c->read_session = 0;
	current = active_session(c, session);
	pthread_mutex_unlock(&c->lock);
	return current;
}
