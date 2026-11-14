#include <Block.h>
#include <CoreFoundation/CoreFoundation.h>
#include <bsm/libbsm.h>
#include <dispatch/dispatch.h>
#include <errno.h>
#include <libproc.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/proc.h>
#include <unistd.h>

#include "../process.h"
#include "status-pixels.h"
#include "status-transport.h"

enum { CONTROL = 0x4d345343, CAPACITY = 16384 };

void
mak4_status_retry_cancel(struct mak4_status_retry *retry)
{
	++retry->generation;
	retry->pending = 0;
}

void
mak4_status_retry_schedule(struct mak4_status_retry *retry,
    void (*changed)(void))
{
	unsigned long generation = retry->generation;

	if (retry->pending)
		return;
	retry->pending = 1;
	dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 20 * NSEC_PER_MSEC),
	    dispatch_get_main_queue(), ^{
		if (generation != retry->generation)
			return;
		retry->pending = 0;
		changed();
	});
}

struct packet {
	mach_msg_header_t header;
	uint32_t length;
	char bytes[CAPACITY];
};

struct endpoint {
	struct endpoint *next;
	char *name;
	pid_t pid;
	uint64_t birth;
	mach_port_t control;
	int pending;
	int retry, refresh;
};

struct mak4_status_host {
	mach_port_t receiver, pixels;
	dispatch_source_t source, bootstrap_source;
	dispatch_queue_t bootstrap_queue;
	dispatch_semaphore_t bootstrap_done;
	pthread_mutex_t lock;
	struct endpoint *endpoints;
	void (^connected)(pid_t, const char *);
	void (^message)(pid_t, const char *, const char *);
	int stopped;
	unsigned references;
};

struct mak4_status_owner {
	mach_port_t receiver, host, pixels;
	pid_t pid;
	CFRunLoopSourceRef source;
	void (^command)(const char *, const char *);
	int stopped;
	unsigned references;
	int retry;
	int delivering;
};

struct received {
	union {
		struct packet packet;
		unsigned char bytes[sizeof(struct packet) + MAX_TRAILER_SIZE];
	} message;
	char *command, *argument;
	pid_t pid;
	mach_port_t control;
};


static void
release(mach_port_t port)
{
	if (MACH_PORT_VALID(port))
		mach_port_deallocate(mach_task_self(), port);
}

static kern_return_t
sendpacket(mach_port_t destination, mach_port_t receiver,
    const char *command, const char *argument)
{
	struct packet packet;
	size_t a, b;
	kern_return_t result;

	a = strlen(command) + 1;
	b = strlen(argument) + 1;
	if (a > CAPACITY || b > CAPACITY - a)
		return KERN_INVALID_ARGUMENT;
	memset(&packet, 0, sizeof(packet));
	packet.length = a + b;
	memcpy(packet.bytes, command, a);
	memcpy(packet.bytes + a, argument, b);
	packet.header.msgh_bits = MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND,
	    receiver ? MACH_MSG_TYPE_MAKE_SEND : 0);
	packet.header.msgh_remote_port = destination;
	packet.header.msgh_local_port = receiver;
	packet.header.msgh_id = CONTROL;
	packet.header.msgh_size = round_msg(sizeof(packet.header) +
	    sizeof(packet.length) + a + b);
	result = mach_msg(&packet.header, MACH_SEND_MSG | MACH_SEND_TIMEOUT,
	    packet.header.msgh_size, 0, MACH_PORT_NULL, 0, MACH_PORT_NULL);
	if (result != KERN_SUCCESS) {
		if (MACH_MSGH_BITS_LOCAL(packet.header.msgh_bits) ==
		    MACH_MSG_TYPE_PORT_SEND)
			release(packet.header.msgh_local_port);
		packet.header.msgh_local_port = MACH_PORT_NULL;
		mach_msg_destroy(&packet.header);
	}
	return result;
}

static kern_return_t
decodepacket(mach_msg_header_t *header, struct received *received)
{
	mach_msg_audit_trailer_t *audit;
	kern_return_t result;
	char *bytes, *separator;
	size_t length;

	result = KERN_INVALID_ARGUMENT;
	if (header->msgh_id != CONTROL ||
	    (header->msgh_bits & MACH_MSGH_BITS_COMPLEX) ||
	    header->msgh_size < sizeof(*header) + sizeof(uint32_t) + 2 ||
	    header->msgh_size > sizeof(struct packet))
		goto done;
	if (header->msgh_remote_port != MACH_PORT_NULL &&
	    (!MACH_PORT_VALID(header->msgh_remote_port) ||
	    MACH_MSGH_BITS_REMOTE(header->msgh_bits) !=
	    MACH_MSG_TYPE_PORT_SEND))
		goto done;
	bytes = ((struct packet *)header)->bytes;
	length = ((struct packet *)header)->length;
	if (length < 2 || length > CAPACITY || header->msgh_size !=
	    round_msg(sizeof(*header) + sizeof(uint32_t) + length))
		goto done;
	separator = memchr(bytes, 0, length);
	if (!separator || separator == bytes + length - 1 ||
	    memchr(separator + 1, 0, bytes + length - separator - 1) !=
	    bytes + length - 1)
		goto done;
	audit = (mach_msg_audit_trailer_t *)((unsigned char *)header +
	    round_msg(header->msgh_size));
	if (audit->msgh_trailer_type != MACH_MSG_TRAILER_FORMAT_0 ||
	    audit->msgh_trailer_size < sizeof(*audit) ||
	    audit_token_to_euid(audit->msgh_audit) != geteuid())
		goto done;
	received->command = bytes;
	received->argument = separator + 1;
	received->pid = audit_token_to_pid(audit->msgh_audit);
	received->control = header->msgh_remote_port;
	header->msgh_remote_port = MACH_PORT_NULL;
	result = KERN_SUCCESS;
done:
	mach_msg_destroy(header);
	return result;
}

static kern_return_t
receivepacket(mach_port_t port, mach_msg_timeout_t timeout,
    struct received *received)
{
	mach_msg_header_t *header;
	kern_return_t result;

	memset(received, 0, sizeof(*received));
	header = &received->message.packet.header;
	result = mach_msg(header, MACH_RCV_MSG | MACH_RCV_TIMEOUT |
	    MACH_RCV_TRAILER_TYPE(MACH_MSG_TRAILER_FORMAT_0) |
	    MACH_RCV_TRAILER_ELEMENTS(MACH_RCV_TRAILER_AUDIT), 0,
	    sizeof(received->message), port, timeout, MACH_PORT_NULL);
	return result == KERN_SUCCESS ? decodepacket(header, received) : result;
}

static void
releasehost(struct mak4_status_host *host)
{
	unsigned left;

	pthread_mutex_lock(&host->lock);
	left = --host->references;
	pthread_mutex_unlock(&host->lock);
	if (left)
		return;
	Block_release(host->connected);
	Block_release(host->message);
	pthread_mutex_destroy(&host->lock);
	free(host);
}

static void
retryendpoint(struct mak4_status_host *host, struct endpoint *endpoint)
{
	char *name;
	mach_port_t control;
	pid_t pid;

	if (host->stopped || endpoint->retry)
		return;
	name = strdup(endpoint->name);
	if (!name)
		return;
	control = endpoint->control;
	if (mach_port_mod_refs(mach_task_self(), control,
	    MACH_PORT_RIGHT_SEND, 1) != KERN_SUCCESS) {
		free(name);
		return;
	}
	pid = endpoint->pid;
	endpoint->retry = 1;
	++host->references;
	dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 20 * NSEC_PER_MSEC),
	    dispatch_get_main_queue(), ^{
		struct endpoint *current;
		kern_return_t result;
		void (^notify)(pid_t, const char *, const char *) = NULL;

		pthread_mutex_lock(&host->lock);
		current = host->endpoints;
		while (current && (current->pending || current->pid != pid ||
		    current->control != control))
			current = current->next;
		if (!host->stopped && current &&
		    current->birth == mak4_process_birth(pid, 1)) {
			current->retry = 0;
			if (current->refresh) {
				result = sendpacket(control, MACH_PORT_NULL,
				    "remote-pixels-retry-all", "");
				if (result == KERN_SUCCESS)
					current->refresh = 0;
				else if (result == MACH_SEND_TIMED_OUT)
					retryendpoint(host, current);
			}
			notify = Block_copy(host->message);
		}
		pthread_mutex_unlock(&host->lock);
		if (notify) {
			notify(pid, "retry", name);
			Block_release(notify);
		}
		release(control);
		free(name);
		releasehost(host);
	});
}

static void
forget_locked(struct mak4_status_host *host, pid_t pid)
{
	struct endpoint **cursor, *endpoint;

	cursor = &host->endpoints;
	while ((endpoint = *cursor)) {
		if (pid && endpoint->pid != pid) {
			cursor = &endpoint->next;
			continue;
		}
		*cursor = endpoint->next;
		release(endpoint->control);
		free(endpoint->name);
		free(endpoint);
	}
}

void
mak4_status_host_forget(struct mak4_status_host *host, pid_t pid)
{
	if (!host)
		return;
	pthread_mutex_lock(&host->lock);
	forget_locked(host, pid);
	pthread_mutex_unlock(&host->lock);
}

static int
accepts_locked(struct mak4_status_host *host, pid_t pid, mach_port_t control)
{
	struct endpoint *endpoint;

	if (host->stopped)
		return 0;
	for (endpoint = host->endpoints; endpoint; endpoint = endpoint->next)
		if (!endpoint->pending && endpoint->pid == pid &&
		    endpoint->control == control &&
		    endpoint->birth == mak4_process_birth(pid, 1))
			return 1;
	return 0;
}

static void
enroll(struct mak4_status_host *host, struct received *received, int async)
{
	struct endpoint *endpoint, **cursor, *old;
	char *end, *name = NULL;
	const char *suffix;
	long pid;
	pid_t connected_pid = 0;
	mach_port_type_t type;
	unsigned pending = 0;

	if (!MACH_PORT_VALID(received->control))
		return;
	pthread_mutex_lock(&host->lock);
	if (host->stopped) {
		pthread_mutex_unlock(&host->lock);
		return;
	}
	if (!strcmp(received->command, "goodbye")) {
		cursor = &host->endpoints;
		while ((old = *cursor)) {
			if (old->pid != received->pid ||
			    old->control != received->control) {
				cursor = &old->next;
				continue;
			}
			*cursor = old->next;
			release(old->control);
			free(old->name);
			free(old);
		}
		pthread_mutex_unlock(&host->lock);
		return;
	}
	if (!strcmp(received->command, "confirm")) {
		for (endpoint = host->endpoints; endpoint;
		    endpoint = endpoint->next)
			if (endpoint->pending &&
			    endpoint->pid == received->pid &&
			    endpoint->control == received->control &&
			    !strcmp(endpoint->name, received->argument) &&
			    endpoint->birth ==
			    mak4_process_birth(received->pid, 1))
				break;
		if (!endpoint || sendpacket(received->control, MACH_PORT_NULL,
		    "bound", received->argument) != KERN_SUCCESS) {
			pthread_mutex_unlock(&host->lock);
			return;
		}
		cursor = &host->endpoints;
		while ((old = *cursor)) {
			if (old == endpoint || old->pid != received->pid) {
				cursor = &old->next;
				continue;
			}
			*cursor = old->next;
			release(old->control);
			free(old->name);
			free(old);
		}
		endpoint->pending = 0;
		connected_pid = endpoint->pid;
		name = strdup(endpoint->name);
		if (async && name)
			++host->references;
		pthread_mutex_unlock(&host->lock);
		if (!name)
			return;
		if (async) {
			dispatch_async(dispatch_get_main_queue(), ^{
				if (!host->stopped)
					host->connected(connected_pid, name);
				free(name);
				releasehost(host);
			});
		} else {
			host->connected(connected_pid, name);
			free(name);
		}
		return;
	}
	if (strcmp(received->command, "hello")) {
		pthread_mutex_unlock(&host->lock);
		return;
	}
	suffix = strrchr(received->argument, '.');
	if (!suffix || !suffix[1]) {
		pthread_mutex_unlock(&host->lock);
		return;
	}
	pid = strtol(suffix + 1, &end, 10);
	if (*end || pid != received->pid) {
		pthread_mutex_unlock(&host->lock);
		return;
	}
	cursor = &host->endpoints;
	while ((old = *cursor)) {
		if (old->birth == mak4_process_birth(old->pid, 1) &&
		    mach_port_type(mach_task_self(), old->control, &type) ==
		    KERN_SUCCESS &&
		    (type & MACH_PORT_TYPE_SEND) &&
		    !(old->pending && old->pid == received->pid)) {
			pending += old->pending;
			cursor = &old->next;
			continue;
		}
		*cursor = old->next;
		release(old->control);
		free(old->name);
		free(old);
	}
	if (pending >= 64) {
		pthread_mutex_unlock(&host->lock);
		return;
	}
	endpoint = calloc(1, sizeof(*endpoint));
	if (!endpoint) {
		pthread_mutex_unlock(&host->lock);
		return;
	}
	endpoint->name = strdup(received->argument);
	endpoint->birth = mak4_process_birth(received->pid, 1);
	if (!endpoint->name || !endpoint->birth ||
	    sendpacket(received->control, host->pixels, "ready",
	    received->argument) != KERN_SUCCESS) {
		free(endpoint->name);
		free(endpoint);
		pthread_mutex_unlock(&host->lock);
		return;
	}
	endpoint->control = received->control;
	received->control = MACH_PORT_NULL;
	endpoint->pid = received->pid;
	endpoint->pending = 1;
	endpoint->next = host->endpoints;
	host->endpoints = endpoint;
	pthread_mutex_unlock(&host->lock);
}

static void
drainhost(struct mak4_status_host *host, int async)
{
	struct received received;
	kern_return_t result;
	unsigned i;
	int stopped;

	for (i = 0; i < 32; i++) {
		pthread_mutex_lock(&host->lock);
		stopped = host->stopped;
		pthread_mutex_unlock(&host->lock);
		if (stopped)
			break;
		result = receivepacket(host->receiver, 0, &received);
		if (result == MACH_RCV_TIMED_OUT)
			break;
		if (result != KERN_SUCCESS)
			continue;
		if (!strcmp(received.command, "status") ||
		    !strcmp(received.command, "tray")) {
			if (async) {
				char *cmd = NULL, *arg = NULL;
				pid_t pid = received.pid;

				pthread_mutex_lock(&host->lock);
				if (accepts_locked(host, received.pid,
				    received.control)) {
					cmd = strdup(received.command);
					arg = strdup(received.argument);
					if (cmd && arg) {
						++host->references;
					} else {
						free(cmd);
						free(arg);
						cmd = arg = NULL;
					}
				}
				pthread_mutex_unlock(&host->lock);
				if (cmd) {
					dispatch_async(
					    dispatch_get_main_queue(), ^{
						if (!host->stopped)
							host->message(pid,
							    cmd, arg);
						free(cmd);
						free(arg);
						releasehost(host);
					});
				}
			} else if (mak4_status_host_accepts(host,
			    received.pid, received.control)) {
				host->message(received.pid, received.command,
				    received.argument);
			}
		} else {
			enroll(host, &received, async);
		}
		release(received.control);
	}
}

static void
finish_bootstrap(struct mak4_status_host *host)
{
	if (!host->bootstrap_source)
		return;
	dispatch_source_cancel(host->bootstrap_source);
	dispatch_semaphore_wait(host->bootstrap_done, DISPATCH_TIME_FOREVER);
	dispatch_release(host->bootstrap_source);
	dispatch_release(host->bootstrap_queue);
	dispatch_release(host->bootstrap_done);
	host->bootstrap_source = NULL;
	host->bootstrap_queue = NULL;
	host->bootstrap_done = NULL;
}

static void
attach_main(struct mak4_status_host *host)
{
	finish_bootstrap(host);
	if (host->stopped)
		return;
	host->source = dispatch_source_create(DISPATCH_SOURCE_TYPE_MACH_RECV,
	    host->receiver, 0, dispatch_get_main_queue());
	if (!host->source)
		return;
	dispatch_source_set_event_handler(host->source, ^{
		drainhost(host, 0);
	});
	dispatch_source_set_cancel_handler(host->source, ^{
		mak4_status_pixels_close(host->receiver);
		dispatch_release(host->source);
		host->source = NULL;
		releasehost(host);
	});
	dispatch_resume(host->source);
	drainhost(host, 0);
}

struct mak4_status_host *
mak4_status_host_start(const char *service, mach_port_t pixels,
    void (^connected)(pid_t, const char *),
    void (^message)(pid_t, const char *, const char *))
{
	struct mak4_status_host *host;
	dispatch_queue_attr_t attr;

	if (!connected || !message || !MACH_PORT_VALID(pixels))
		return NULL;
	host = calloc(1, sizeof(*host));
	if (!host)
		return NULL;
	host->references = 2;
	if (pthread_mutex_init(&host->lock, NULL)) {
		free(host);
		return NULL;
	}
	attr = dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL,
	    QOS_CLASS_USER_INTERACTIVE, 0);
	host->bootstrap_queue = dispatch_queue_create("org.mak4.status-host",
	    attr);
	host->bootstrap_done = dispatch_semaphore_create(0);
	if (!host->bootstrap_queue || !host->bootstrap_done)
		goto fail;
	if (mak4_status_pixels_listen(service, &host->receiver) !=
	    KERN_SUCCESS)
		goto fail;
	host->bootstrap_source = dispatch_source_create(
	    DISPATCH_SOURCE_TYPE_MACH_RECV, host->receiver, 0,
	    host->bootstrap_queue);
	if (!host->bootstrap_source) {
		mak4_status_pixels_close(host->receiver);
		goto fail;
	}
	host->pixels = pixels;
	host->connected = Block_copy(connected);
	host->message = Block_copy(message);
	dispatch_source_set_event_handler(host->bootstrap_source, ^{
		drainhost(host, 1);
	});
	dispatch_source_set_cancel_handler(host->bootstrap_source, ^{
		dispatch_semaphore_signal(host->bootstrap_done);
	});
	dispatch_resume(host->bootstrap_source);
	/* Hand off to the main queue once startup finishes blocking it. */
	dispatch_async(dispatch_get_main_queue(), ^{
		attach_main(host);
		releasehost(host);
	});
	return host;
fail:
	if (host->bootstrap_queue)
		dispatch_release(host->bootstrap_queue);
	if (host->bootstrap_done)
		dispatch_release(host->bootstrap_done);
	pthread_mutex_destroy(&host->lock);
	free(host);
	return NULL;
}

void
mak4_status_host_stop(struct mak4_status_host *host)
{
	if (!host)
		return;
	pthread_mutex_lock(&host->lock);
	if (host->stopped) {
		pthread_mutex_unlock(&host->lock);
		return;
	}
	host->stopped = 1;
	forget_locked(host, 0);
	pthread_mutex_unlock(&host->lock);
	if (host->bootstrap_source) {
		finish_bootstrap(host);
		mak4_status_pixels_close(host->receiver);
		releasehost(host);
	} else if (host->source) {
		dispatch_source_cancel(host->source);
	}
}

static int
has_locked(struct mak4_status_host *host, const char *name)
{
	struct endpoint *endpoint;
	mach_port_type_t type;

	if (host->stopped || !name)
		return 0;
	for (endpoint = host->endpoints; endpoint; endpoint = endpoint->next)
		if (!endpoint->pending && !strcmp(endpoint->name, name) &&
		    endpoint->birth == mak4_process_birth(endpoint->pid, 1) &&
		    mach_port_type(mach_task_self(), endpoint->control,
		    &type) ==
		    KERN_SUCCESS && (type & MACH_PORT_TYPE_SEND))
			return 1;
	return 0;
}

int
mak4_status_host_has(struct mak4_status_host *host, const char *name)
{
	int result;

	if (!host)
		return 0;
	pthread_mutex_lock(&host->lock);
	result = has_locked(host, name);
	pthread_mutex_unlock(&host->lock);
	return result;
}

int
mak4_status_host_has_pid(struct mak4_status_host *host, pid_t pid)
{
	struct endpoint *endpoint;
	int result = 0;

	if (!host)
		return 0;
	pthread_mutex_lock(&host->lock);
	if (!host->stopped) {
		for (endpoint = host->endpoints; endpoint;
		    endpoint = endpoint->next)
			if (endpoint->pid == pid &&
			    has_locked(host, endpoint->name)) {
				result = 1;
				break;
			}
	}
	pthread_mutex_unlock(&host->lock);
	return result;
}

static int
command_locked(struct mak4_status_host *host, const char *name,
    const char *command, const char *argument)
{
	struct endpoint *endpoint;
	kern_return_t result;

	if (host->stopped)
		return -1;
	for (endpoint = host->endpoints; endpoint; endpoint = endpoint->next) {
		if (endpoint->pending || strcmp(endpoint->name, name))
			continue;
		if (endpoint->birth != mak4_process_birth(endpoint->pid, 1))
			return 0;
		result = sendpacket(endpoint->control, MACH_PORT_NULL,
		    command, argument);
		if (result == MACH_SEND_TIMED_OUT &&
		    (!strcmp(command, "remote-layout") ||
		    !strcmp(command, "remote-status-layout")))
			retryendpoint(host, endpoint);
		return result == KERN_SUCCESS;
	}
	return -1;
}

int
mak4_status_host_command(struct mak4_status_host *host, const char *name,
    const char *command, const char *argument)
{
	int result;

	if (!host)
		return -1;
	pthread_mutex_lock(&host->lock);
	result = command_locked(host, name, command, argument);
	pthread_mutex_unlock(&host->lock);
	return result;
}

int
mak4_status_host_command_pid(struct mak4_status_host *host, pid_t pid,
    const char *command, const char *argument)
{
	struct endpoint *endpoint;
	int result = -1;

	if (!host)
		return -1;
	pthread_mutex_lock(&host->lock);
	if (!host->stopped) {
		for (endpoint = host->endpoints; endpoint;
		    endpoint = endpoint->next)
			if (!endpoint->pending && endpoint->pid == pid) {
				result = command_locked(host, endpoint->name,
				    command, argument);
				break;
			}
	}
	pthread_mutex_unlock(&host->lock);
	return result;
}

int
mak4_status_host_accepts(struct mak4_status_host *host, pid_t pid,
    mach_port_t control)
{
	int result;

	if (!host)
		return 0;
	pthread_mutex_lock(&host->lock);
	result = accepts_locked(host, pid, control);
	pthread_mutex_unlock(&host->lock);
	return result;
}

int
mak4_status_host_retry(struct mak4_status_host *host, pid_t pid,
    mach_port_t control, uint64_t identity)
{
	char argument[32];
	struct endpoint *endpoint;
	kern_return_t result;

	if (!host)
		return 0;
	pthread_mutex_lock(&host->lock);
	if (!accepts_locked(host, pid, control)) {
		pthread_mutex_unlock(&host->lock);
		return 0;
	}
	snprintf(argument, sizeof(argument), "%llu",
	    (unsigned long long)identity);
	result = sendpacket(control, MACH_PORT_NULL, "remote-pixels-retry",
	    argument);
	if (result == MACH_SEND_TIMED_OUT)
		for (endpoint = host->endpoints; endpoint;
		    endpoint = endpoint->next)
			if (!endpoint->pending && endpoint->pid == pid &&
			    endpoint->control == control) {
				endpoint->refresh = 1;
				retryendpoint(host, endpoint);
				break;
			}
	pthread_mutex_unlock(&host->lock);
	return result == KERN_SUCCESS;
}

static void
releaseowner(struct mak4_status_owner *owner)
{
	if (--owner->references)
		return;
	release(owner->host);
	release(owner->pixels);
	if (owner->command)
		Block_release(owner->command);
	free(owner);
}

static mach_port_t
ownerport(void *context)
{
	return ((struct mak4_status_owner *)context)->receiver;
}

static void *
ownerinput(void *message, CFIndex size, CFAllocatorRef allocator,
    void *context)
{
	struct mak4_status_owner *owner = context;
	struct received received = {0};

	(void)allocator;
	++owner->references;
	if (size >= (CFIndex)sizeof(mach_msg_header_t) &&
	    decodepacket(message, &received) == KERN_SUCCESS) {
		if (!owner->stopped && received.pid == owner->pid &&
		    !received.control) {
			owner->delivering++;
			owner->command(received.command, received.argument);
			owner->delivering--;
		}
		release(received.control);
	}
	releaseowner(owner);
	return NULL;
}

struct mak4_status_owner *
mak4_status_owner_bind(mach_port_t offered, const char *name,
    void (^command)(const char *, const char *))
{
	struct mak4_status_owner *owner;
	struct received received;
	kern_return_t result;
	mach_port_type_t type;
	CFRunLoopSourceContext1 context = {0};

	if (!command || !MACH_PORT_VALID(offered))
		return NULL;
	if (mach_port_type(mach_task_self(), offered, &type) != KERN_SUCCESS ||
	    !(type & MACH_PORT_TYPE_SEND))
		return NULL;
	owner = calloc(1, sizeof(*owner));
	if (!owner)
		return NULL;
	owner->references = 1;
	result = mach_port_mod_refs(mach_task_self(), offered,
	    MACH_PORT_RIGHT_SEND, 1);
	if (result != KERN_SUCCESS)
		goto fail;
	owner->host = offered;
	result = mach_port_allocate(mach_task_self(), MACH_PORT_RIGHT_RECEIVE,
	    &owner->receiver);
	if (result != KERN_SUCCESS)
		goto fail;
	if (sendpacket(offered, owner->receiver, "hello", name) !=
	    KERN_SUCCESS)
		goto fail;
	result = receivepacket(owner->receiver, 250, &received);
	if (result != KERN_SUCCESS)
		goto fail;
	if (strcmp(received.command, "ready") ||
	    strcmp(received.argument, name) ||
	    !MACH_PORT_VALID(received.control)) {
		release(received.control);
		goto fail;
	}
	owner->pixels = received.control;
	owner->pid = received.pid;
	owner->command = Block_copy(command);
	result = sendpacket(offered, owner->receiver, "confirm", name);
	if (result == KERN_SUCCESS) {
		result = receivepacket(owner->receiver, 250, &received);
		if (result == KERN_SUCCESS && (received.pid != owner->pid ||
		    received.control || strcmp(received.command, "bound") ||
		    strcmp(received.argument, name))) {
			release(received.control);
			result = KERN_INVALID_ARGUMENT;
		}
	}
	if (result != KERN_SUCCESS)
		goto fail;
	context.version = 1;
	context.info = owner;
	context.getPort = ownerport;
	context.perform = ownerinput;
	owner->source = CFRunLoopSourceCreate(NULL, 0, (void *)&context);
	if (!owner->source)
		goto fail;
	CFRunLoopAddSource(CFRunLoopGetMain(), owner->source,
	    kCFRunLoopCommonModes);
	CFRunLoopAddSource(CFRunLoopGetMain(), owner->source,
	    CFSTR("NSEventTrackingRunLoopMode"));
	CFRunLoopAddSource(CFRunLoopGetMain(), owner->source,
	    CFSTR("NSModalPanelRunLoopMode"));
	return owner;
fail:
	if (MACH_PORT_VALID(owner->receiver))
		mach_port_mod_refs(mach_task_self(), owner->receiver,
		    MACH_PORT_RIGHT_RECEIVE, -1);
	releaseowner(owner);
	return NULL;
}

void
mak4_status_owner_stop(struct mak4_status_owner *owner)
{
	if (!owner || owner->stopped)
		return;
	owner->stopped = 1;
	sendpacket(owner->host, owner->receiver, "goodbye", "");
	CFRunLoopSourceInvalidate(owner->source);
	CFRelease(owner->source);
	owner->source = NULL;
	mach_port_mod_refs(mach_task_self(), owner->receiver,
	    MACH_PORT_RIGHT_RECEIVE, -1);
	owner->receiver = MACH_PORT_NULL;
	releaseowner(owner);
}

int
mak4_status_owner_live(struct mak4_status_owner *owner)
{
	mach_port_type_t type;

	return owner && !owner->stopped &&
	    mach_port_type(mach_task_self(), owner->host, &type) ==
	    KERN_SUCCESS && (type & MACH_PORT_TYPE_SEND) &&
	    mach_port_type(mach_task_self(), owner->pixels, &type) ==
	    KERN_SUCCESS && (type & MACH_PORT_TYPE_SEND);
}

int
mak4_status_transport_available(struct mak4_status_owner *owner,
    const char *local, const char *service)
{
	CFStringRef name;
	CFMessagePortRef port;

	if (mak4_status_owner_live(owner))
		return 1;
	name = CFStringCreateWithCString(NULL, local, kCFStringEncodingUTF8);
	if (!name)
		return 0;
	port = CFMessagePortCreateRemote(NULL, name);
	CFRelease(name);
	if (!port)
		return 0;
	CFRelease(port);
	return mak4_status_pixels_available(service);
}

int
mak4_status_owner_receiving(struct mak4_status_owner *owner)
{
	return owner && owner->delivering;
}

int
mak4_status_owner_replace(struct mak4_status_owner **owner,
    const char *offered, const char *name,
    void (^command)(const char *, const char *))
{
	struct mak4_status_owner *next;
	char *end;
	unsigned long port;

	errno = 0;
	port = strtoul(offered, &end, 10);
	if (!*offered || *end || errno || port > UINT32_MAX)
		return 0;
	next = mak4_status_owner_bind((mach_port_t)port, name, command);
	if (!next)
		return 0;
	mak4_status_owner_stop(*owner);
	*owner = next;
	return 1;
}

kern_return_t
mak4_status_owner_message(struct mak4_status_owner *owner,
    const char *command, const char *argument)
{
	kern_return_t result;

	if (!owner || owner->stopped)
		return MACH_SEND_INVALID_DEST;
	result = sendpacket(owner->host, owner->receiver, command, argument);
	if (result == MACH_SEND_TIMED_OUT && !owner->retry) {
		owner->retry = 1;
		++owner->references;
		dispatch_after(
		    dispatch_time(DISPATCH_TIME_NOW, 20 * NSEC_PER_MSEC),
		    dispatch_get_main_queue(), ^{
			owner->retry = 0;
			if (!owner->stopped) {
				owner->delivering++;
				owner->command("remote-transport-retry", "");
				owner->delivering--;
			}
			releaseowner(owner);
		});
	}
	return result;
}

kern_return_t
mak4_status_owner_publish(struct mak4_status_owner *owner, uint64_t identity,
    IOSurfaceRef candidate, IOSurfaceRef *current, int *published)
{
	*published = 0;
	if (!owner || owner->stopped)
		return MACH_SEND_INVALID_DEST;
	return mak4_status_publish_pixels_to(owner->pixels, owner->receiver,
	    identity, candidate, current, published);
}
