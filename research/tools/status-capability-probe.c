#include <CoreGraphics/CoreGraphics.h>
#include <IOSurface/IOSurfaceRef.h>
#include <bsm/libbsm.h>
#include <errno.h>
#include <mach/mach.h>
#include <sandbox.h>
#include <servers/bootstrap.h>
#include <signal.h>
#include <spawn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "../../src/menubar/status-pixels.h"

enum { ENROLL = 0x4d344501, OFFER, LAYOUT, RECONNECT, FINISH };

#pragma pack(push, 4)
struct Enrollment {
	mach_msg_header_t header;
	mach_msg_body_t body;
	mach_msg_port_descriptor_t task;
};

struct Command {
	mach_msg_header_t header;
	uint64_t value;
};
#pragma pack(pop)

extern char **environ;

static pid_t activeowner;

static void
cleanup(void)
{
	if (activeowner <= 0)
		return;
	kill(activeowner, SIGKILL);
	while (waitpid(activeowner, NULL, 0) < 0 && errno == EINTR)
		;
}

static void
require(int value, const char *operation)
{
	if (value)
		return;
	fprintf(stderr, "status-capability-probe: %s\n", operation);
	exit(1);
}

static void
check(kern_return_t result, const char *operation)
{
	if (result == KERN_SUCCESS)
		return;
	fprintf(stderr, "status-capability-probe: %s: %s (%d)\n",
	    operation, mach_error_string(result), result);
	exit(1);
}

static mach_port_t
receiver(void)
{
	mach_port_t port;

	check(mach_port_allocate(mach_task_self(), MACH_PORT_RIGHT_RECEIVE,
	    &port), "allocate receiver");
	return port;
}

static void
sendcommand(mach_port_t port, int command, uint64_t value)
{
	struct Command message = {0};

	message.header.msgh_bits = MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND, 0);
	message.header.msgh_remote_port = port;
	message.header.msgh_size = sizeof(message);
	message.header.msgh_id = command;
	message.value = value;
	check(mach_msg(&message.header, MACH_SEND_MSG | MACH_SEND_TIMEOUT,
	    sizeof(message), 0, MACH_PORT_NULL, 3000, MACH_PORT_NULL),
	    "send control command");
}

static uint64_t
receivecommand(mach_port_t port, int command)
{
	union {
		struct Command command;
		unsigned char bytes[sizeof(struct Command) + MAX_TRAILER_SIZE];
	} message;
	uint64_t value;

	check(mach_msg(&message.command.header,
	    MACH_RCV_MSG | MACH_RCV_TIMEOUT, 0, sizeof(message), port, 3000,
	    MACH_PORT_NULL), "receive command");
	require(message.command.header.msgh_size == sizeof(struct Command) &&
	    message.command.header.msgh_id == command &&
	    !(message.command.header.msgh_bits & MACH_MSGH_BITS_COMPLEX),
	    "control command ABI");
	value = message.command.value;
	mach_msg_destroy(&message.command.header);
	return value;
}

/* Enrollment supplies the task right an injector would already hold. */
static int
owner(const char *name)
{
	struct Enrollment enrollment = {0};
	mach_port_t bootstrap, control, host, denied = MACH_PORT_NULL;
	IOSurfaceRef surface;
	IOSurfaceRef current = NULL;
	CGContextRef context;
	char *error = NULL;
	unsigned round;
	int published;

	check(bootstrap_look_up(bootstrap_port, name, &bootstrap),
	    "fixture enrollment lookup");
	control = receiver();
	/* Isolate transport policy from graphics-service initialization. */
	surface = mak4_status_pixels_create(4, 4);
	require(surface != NULL, "create owner surface");
	context = mak4_status_pixels_lock(surface);
	require(context != NULL, "lock owner surface");
	CGContextSetRGBFillColor(context, 1, 0, 0, 1);
	CGContextFillRect(context, CGRectMake(0, 0, 4, 4));
	require(mak4_status_pixels_unlock(surface, context), "unlock surface");
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
	require(sandbox_init("(version 1)(allow default)"
	    "(deny mach-lookup)(deny mach-register)", 0, &error) == 0,
	    error ? error : "apply sandbox");
#pragma clang diagnostic pop
	require(bootstrap_look_up(bootstrap_port, name, &denied) ==
	    BOOTSTRAP_NOT_PRIVILEGED, "sandbox must refuse lookup");
	require(mak4_status_pixels_listen(name, &denied) ==
	    BOOTSTRAP_NOT_PRIVILEGED, "sandbox must refuse registration");
	require(denied == MACH_PORT_NULL, "failed registration cleanup");
	enrollment.header.msgh_bits =
	    MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND, MACH_MSG_TYPE_MAKE_SEND) |
	    MACH_MSGH_BITS_COMPLEX;
	enrollment.header.msgh_remote_port = bootstrap;
	enrollment.header.msgh_local_port = control;
	enrollment.header.msgh_size = sizeof(enrollment);
	enrollment.header.msgh_id = ENROLL;
	enrollment.body.msgh_descriptor_count = 1;
	enrollment.task.name = mach_task_self();
	enrollment.task.type = MACH_MSG_PORT_DESCRIPTOR;
	enrollment.task.disposition = MACH_MSG_TYPE_COPY_SEND;
	check(mach_msg(&enrollment.header, MACH_SEND_MSG | MACH_SEND_TIMEOUT,
	    sizeof(enrollment), 0, MACH_PORT_NULL, 3000, MACH_PORT_NULL),
	    "send task and return capability after sandbox");
	check(mach_port_deallocate(mach_task_self(), bootstrap),
	    "drop fixture enrollment capability");
	for (round = 1; round <= 2; round++) {
		host = (mach_port_t)receivecommand(control, OFFER);
		check(mak4_status_publish_pixels_to(host, control, round,
		    surface, &current, &published),
		    "publish through injected capability");
		require(published && current == surface,
		    "retain published session frame");
		check(mak4_status_publish_pixels_to(host, control, round,
		    surface, &current, &published), "suppress unchanged frame");
		require(!published, "unchanged frame not queued");
		require(receivecommand(control, LAYOUT) == round,
		    "receive layout/input through return capability");
		check(mak4_status_send_pixels(host, round + 10, surface,
		    MACH_PORT_NULL),
		    "acknowledge applied control");
		require(receivecommand(control, RECONNECT) == round,
		    "host retirement command");
		require(mak4_status_publish_pixels_to(host, control, round + 20,
		    surface, &current, &published) ==
		    MACH_SEND_INVALID_DEST, "dead host must fail delivery");
		require(!published && current == surface,
		    "failed delivery preserves session frame");
		CFRelease(current);
		current = NULL;
		check(mach_port_deallocate(mach_task_self(), host),
		    "drop retired capability");
	}
	require(receivecommand(control, FINISH) == 0, "finish owner");
	CFRelease(surface);
	check(mach_port_mod_refs(mach_task_self(), control,
	    MACH_PORT_RIGHT_RECEIVE, -1), "close owner control");
	return 0;
}

static void
enroll(mach_port_t port, pid_t child, mach_port_t *task,
    mach_port_t *control)
{
	union {
		struct Enrollment enrollment;
		unsigned char bytes[sizeof(struct Enrollment) +
		    MAX_TRAILER_SIZE];
	} message;
	struct Enrollment *request = &message.enrollment;
	mach_msg_audit_trailer_t *audit;

	check(mach_msg(&request->header, MACH_RCV_MSG | MACH_RCV_TIMEOUT |
	    MACH_RCV_TRAILER_TYPE(MACH_MSG_TRAILER_FORMAT_0) |
	    MACH_RCV_TRAILER_ELEMENTS(MACH_RCV_TRAILER_AUDIT), 0,
	    sizeof(message), port, 5000, MACH_PORT_NULL),
	    "receive enrollment");
	require(request->header.msgh_id == ENROLL &&
	    request->header.msgh_size == sizeof(*request) &&
	    (request->header.msgh_bits & MACH_MSGH_BITS_COMPLEX) &&
	    request->body.msgh_descriptor_count == 1 &&
	    request->task.type == MACH_MSG_PORT_DESCRIPTOR &&
	    request->task.disposition == MACH_MSG_TYPE_PORT_SEND &&
	    MACH_MSGH_BITS_REMOTE(request->header.msgh_bits) ==
	    MACH_MSG_TYPE_PORT_SEND, "enrollment ABI");
	audit = (mach_msg_audit_trailer_t *)(message.bytes +
	    round_msg(request->header.msgh_size));
	require(audit->msgh_trailer_type == MACH_MSG_TRAILER_FORMAT_0 &&
	    audit->msgh_trailer_size >= sizeof(*audit) &&
	    audit_token_to_pid(audit->msgh_audit) == child &&
	    audit_token_to_euid(audit->msgh_audit) == geteuid(),
	    "enrollment must belong to spawned owner");
	*task = request->task.name;
	*control = request->header.msgh_remote_port;
	request->task.name = MACH_PORT_NULL;
	request->header.msgh_remote_port = MACH_PORT_NULL;
	mach_msg_destroy(&request->header);
}

static mach_port_t
receivepixels(mach_port_t port, pid_t child, uint64_t expected)
{
	IOSurfaceRef surface;
	uint64_t identity;
	pid_t pid;
	unsigned char *pixels;
	mach_port_t control;

	check(mak4_status_receive_pixels(port, 3000, &pid, &identity,
	    &surface, &control), "receive sandbox pixels");
	require(pid == child && identity == expected,
	    "pixel owner and identity");
	require(IOSurfaceGetWidth(surface) == 4 &&
	    IOSurfaceGetHeight(surface) == 4, "pixel geometry");
	check(IOSurfaceLock(surface, kIOSurfaceLockReadOnly, NULL),
	    "lock received pixels");
	pixels = IOSurfaceGetBaseAddress(surface);
	require(pixels[0] == 0 && pixels[1] == 0 && pixels[2] == 255 &&
	    pixels[3] == 255, "pixel content");
	check(IOSurfaceUnlock(surface, kIOSurfaceLockReadOnly, NULL),
	    "unlock received pixels");
	CFRelease(surface);
	return control;
}

static void
session(const char *program, unsigned generation)
{
	char name[96];
	char *args[] = {(char *)program, "--owner", name, NULL};
	mach_port_t endpoint, task, control, host, remote, returned;
	kern_return_t result;
	pid_t child, waited;
	unsigned round, attempt;
	int status;

	snprintf(name, sizeof(name), "org.mak4.test.capability.%d.%u",
	    (int)getpid(), generation);
	check(mak4_status_pixels_listen(name, &endpoint), "fixture endpoint");
	require(posix_spawn(&child, program, NULL, NULL, args, environ) == 0,
	    "spawn sandbox owner");
	activeowner = child;
	enroll(endpoint, child, &task, &control);
	check(mak4_status_pixels_close(endpoint),
	    "close enrollment endpoint");
	for (round = 1; round <= 2; round++) {
		host = receiver();
		check(mach_port_insert_right(mach_task_self(), host, host,
		    MACH_MSG_TYPE_MAKE_SEND), "host send right");
		/* The owner gets only a send right. */
		remote = 0x4003;
		for (attempt = 0; attempt < 32; attempt++, remote += 0x100) {
			result = mach_port_insert_right(task, remote, host,
			    MACH_MSG_TYPE_COPY_SEND);
			if (result != KERN_NAME_EXISTS &&
			    result != KERN_RIGHT_EXISTS)
				break;
		}
		check(result, "insert send capability into sandboxed task");
		sendcommand(control, OFFER, remote);
		returned = receivepixels(host, child, round);
		require(MACH_PORT_VALID(returned), "pixel return capability");
		check(mach_port_deallocate(mach_task_self(), control),
		    "replace prior control capability");
		control = returned;
		sendcommand(control, LAYOUT, round);
		returned = receivepixels(host, child, round + 10);
		require(returned == MACH_PORT_NULL,
		    "legacy packet has no control capability");
		check(mak4_status_pixels_close(host), "retire host endpoint");
		sendcommand(control, RECONNECT, round);
	}
	sendcommand(control, FINISH, 0);
	do {
		waited = waitpid(child, &status, 0);
	} while (waited < 0 && errno == EINTR);
	if (waited == child)
		activeowner = 0;
	require(waited == child && WIFEXITED(status) && !WEXITSTATUS(status),
	    "sandbox owner exits successfully");
	check(mach_port_deallocate(mach_task_self(), task),
	    "release owner task");
	check(mach_port_deallocate(mach_task_self(), control),
	    "release owner control");
}

int
main(int argc, char **argv)
{
	if (argc == 3 && !strcmp(argv[1], "--owner"))
		return owner(argv[2]);
	require(argc == 1, "usage: status-capability-probe");
	require(atexit(cleanup) == 0, "register owner cleanup");
	session(argv[0], 1);
	session(argv[0], 2);
	puts("PASS: sandbox lookup/registration refusal, task-inserted pixel "
	    "capability, return control, host replacement and owner restart");
	return 0;
}
