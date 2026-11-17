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

static void
release(struct mak4_reveal_events *events)
{
	if (--events->references)
		return;
	Block_release(events->changed);
	free(events);
}

static mach_port_t
port(void *context)
{
	return ((struct mak4_reveal_events *)context)->port;
}

static void *
receive(void *bytes, CFIndex size, CFAllocatorRef allocator, void *context)
{
	struct mak4_reveal_events *events = context;
	mach_msg_header_t *message = bytes;

	(void)allocator;
	++events->references;
	if (!events->stopped && size == sizeof(*message) &&
	    message->msgh_size == sizeof(*message) &&
	    !(message->msgh_bits & MACH_MSGH_BITS_COMPLEX) &&
	    message->msgh_id == events->token)
		events->changed();
	mach_msg_destroy(message);
	release(events);
	return NULL;
}

struct mak4_reveal_events *
mak4_reveal_events_start(const char *name, void (^changed)(void))
{
	struct mak4_reveal_events *events;
	CFRunLoopSourceContext1 context = {0};

	if (!name || !*name || !changed)
		return NULL;
	events = calloc(1, sizeof(*events));
	if (!events)
		return NULL;
	events->references = 1;
	events->changed = Block_copy(changed);
	if (!events->changed || notify_register_mach_port(name, &events->port,
	    0, &events->token) != NOTIFY_STATUS_OK) {
		release(events);
		return NULL;
	}
	context.version = 1;
	context.info = events;
	context.getPort = port;
	context.perform = receive;
	events->source = CFRunLoopSourceCreate(NULL, 0, (void *)&context);
	if (!events->source) {
		notify_cancel(events->token);
		release(events);
		return NULL;
	}
	CFRunLoopAddSource(CFRunLoopGetMain(), events->source,
	    kCFRunLoopCommonModes);
	CFRunLoopAddSource(CFRunLoopGetMain(), events->source,
	    CFSTR("NSEventTrackingRunLoopMode"));
	CFRunLoopAddSource(CFRunLoopGetMain(), events->source,
	    CFSTR("NSModalPanelRunLoopMode"));
	return events;
}

void
mak4_reveal_events_stop(struct mak4_reveal_events *events)
{
	if (!events || events->stopped)
		return;
	events->stopped = 1;
	CFRunLoopSourceInvalidate(events->source);
	CFRelease(events->source);
	/* notify_cancel disposes the port allocated by the registration. */
	notify_cancel(events->token);
	release(events);
}
