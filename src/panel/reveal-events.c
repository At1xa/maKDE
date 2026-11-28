#include <Block.h>
#include <CoreFoundation/CoreFoundation.h>
#include <mach/mach.h>
#include <notify.h>
#include <stdlib.h>
#include "reveal-events.h"

struct mak4_reveal_events {
	CFRunLoopSourceRef source;
	mach_port_t port;
	int token, stopped;
	unsigned references;
	void (^changed)(void);
};

static void release(struct mak4_reveal_events *ev) {
	if (--ev->references) return;
	Block_release(ev->changed); free(ev);
}

static mach_port_t port(void *ctx) { return ((struct mak4_reveal_events *)ctx)->port; }

static void *receive(void *bytes, CFIndex size, CFAllocatorRef alloc, void *ctx) {
	struct mak4_reveal_events *ev = ctx;
	mach_msg_header_t *msg = bytes;
	(void)alloc;
	++ev->references;
	if (!ev->stopped && size == sizeof(*msg) && msg->msgh_size == sizeof(*msg) &&
	    !(msg->msgh_bits & MACH_MSGH_BITS_COMPLEX) && msg->msgh_id == ev->token)
		ev->changed();
	mach_msg_destroy(msg);
	release(ev);
	return NULL;
}

struct mak4_reveal_events *mak4_reveal_events_start(const char *name, void (^changed)(void)) {
	struct mak4_reveal_events *ev;
	CFRunLoopSourceContext1 ctx = {0};
	CFStringRef modes[3] = {kCFRunLoopCommonModes, CFSTR("NSEventTrackingRunLoopMode"), CFSTR("NSModalPanelRunLoopMode")};
	if (!name || !*name || !changed || !(ev = calloc(1, sizeof(*ev)))) return NULL;
	ev->references = 1; ev->changed = Block_copy(changed);
	if (!ev->changed || notify_register_mach_port(name, &ev->port, 0, &ev->token) != NOTIFY_STATUS_OK) {
		release(ev); return NULL;
	}
	ctx.version = 1; ctx.info = ev; ctx.getPort = port; ctx.perform = receive;
	if (!(ev->source = CFRunLoopSourceCreate(NULL, 0, (void *)&ctx))) {
		notify_cancel(ev->token); release(ev); return NULL;
	}
	for (size_t i = 0; i < 3; i++) CFRunLoopAddSource(CFRunLoopGetMain(), ev->source, modes[i]);
	return ev;
}

void mak4_reveal_events_stop(struct mak4_reveal_events *ev) {
	if (!ev || ev->stopped) return;
	ev->stopped = 1;
	CFRunLoopSourceInvalidate(ev->source); CFRelease(ev->source);
	notify_cancel(ev->token);
	release(ev);
}
