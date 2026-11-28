#include <CoreFoundation/CoreFoundation.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include "docking.h"
#include "space-state.h"
#include "space-reveal.h"

struct mak4_space_entry {
	struct mak4_space_entry *next;
	char *key;
	pid_t front, owner;
	uint64_t reveal_space;
	double reveal;
	int reveal_valid;
};

static struct mak4_space_entry *find(const struct mak4_space_state *s, const char *key) {
	for (struct mak4_space_entry *e = s->entries; e; e = e->next) if (!strcmp(e->key, key)) return e;
	return NULL;
}

static struct mak4_space_entry *insert(struct mak4_space_state *s, const char *key) {
	struct mak4_space_entry **link = &s->entries, *e;
	while (*link && strcmp((*link)->key, key) < 0) link = &(*link)->next;
	if (*link && !strcmp((*link)->key, key)) return *link;
	if (!(e = calloc(1, sizeof(*e))) || !(e->key = strdup(key))) abort();
	e->next = *link;
	return (*link = e);
}

double mak4_space_reveal(struct mak4_space_state *s, const char *key, uint64_t space, int refresh) {
	struct mak4_space_entry *e = insert(s, key);
	double v;
	if (e->reveal_space != space) { e->reveal_space = space; e->reveal = 0; e->reveal_valid = 0; }
	if ((refresh || !e->reveal_valid) && (v = mak4_space_reveal_read(space)) >= 0 && v <= 1) {
		e->reveal = v; e->reveal_valid = 1;
	}
	return e->reveal;
}

void mak4_space_reveals_invalidate(struct mak4_space_state *s) {
	for (struct mak4_space_entry *e = s->entries; e; e = e->next) e->reveal_valid = 0;
}

void mak4_space_reveals_reset(struct mak4_space_state *s) {
	for (struct mak4_space_entry *e = s->entries; e; e = e->next) { e->reveal = 0; e->reveal_valid = 0; }
}

pid_t mak4_space_front(const struct mak4_space_state *s, const char *k) { struct mak4_space_entry *e = find(s, k); return e ? e->front : 0; }
pid_t mak4_space_owner(const struct mak4_space_state *s, const char *k) { struct mak4_space_entry *e = find(s, k); return e ? e->owner : 0; }
void mak4_space_set_front(struct mak4_space_state *s, const char *k, pid_t pid) { insert(s, k)->front = pid; }

size_t mak4_space_count(const struct mak4_space_state *s) {
	size_t n = 0;
	for (struct mak4_space_entry *e = s->entries; e; e = e->next) n++;
	return n;
}

pid_t mak4_space_select_owner(struct mak4_space_state *s, const char *key, pid_t fallback) {
	struct mak4_space_entry *e = insert(s, key);
	return (e->owner = e->front > 0 ? e->front : fallback);
}

void mak4_space_forget_pid(struct mak4_space_state *s, pid_t pid) {
	for (struct mak4_space_entry *e = s->entries; e; e = e->next) {
		if (e->front == pid) e->front = 0;
		if (e->owner == pid) e->owner = 0;
	}
}

static int keep(const char *key, void *ctx) {
	CFStringRef str = CFStringCreateWithCString(NULL, key, kCFStringEncodingUTF8);
	int present;
	if (!str) abort();
	present = CFSetContainsValue(ctx, str);
	CFRelease(str);
	return present;
}

void mak4_space_retain(struct mak4_space_state *s, struct mak4_docking *docking, CFSetRef keys) {
	struct mak4_space_entry **link = &s->entries, *e;
	if (!keys || !CFSetGetCount(keys)) return;
	while ((e = *link)) {
		if (keep(e->key, (void *)keys)) { link = &e->next; continue; }
		*link = e->next; free(e->key); free(e);
	}
	mak4_docking_prune(docking, keep, (void *)keys);
}

CFStringRef mak4_space_fronts(const struct mak4_space_state *s) {
	CFMutableStringRef msg = CFStringCreateMutable(NULL, 0);
	if (!msg) abort();
	for (struct mak4_space_entry *e = s->entries; e; e = e->next) {
		CFStringRef key;
		if (e->front <= 0) continue;
		if (!(key = CFStringCreateWithCString(NULL, e->key, kCFStringEncodingUTF8))) abort();
		CFStringAppendFormat(msg, NULL, CFSTR("%@%@=%d"), CFStringGetLength(msg) ? CFSTR(" ") : CFSTR(""), key, e->front);
		CFRelease(key);
	}
	return msg;
}

void mak4_space_clear(struct mak4_space_state *s) {
	for (struct mak4_space_entry *e = s->entries, *next; e; e = next) { next = e->next; free(e->key); free(e); }
	s->entries = NULL;
}

int mak4_space_merge_fronts(struct mak4_space_state *dst, const struct mak4_space_state *src) {
	int changed = 0;
	for (struct mak4_space_entry *e = src->entries; e; e = e->next)
		if (e->front > 0 && !mak4_space_front(dst, e->key)) { mak4_space_set_front(dst, e->key, e->front); changed = 1; }
	return changed;
}
