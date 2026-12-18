#define TEST_FOUNDATION
#define TEST_MACH
#include <CoreFoundation/CoreFoundation.h>
#include "helpers.h"
#include <Block.h>
#include <CoreGraphics/CoreGraphics.h>
#include <IOSurface/IOSurface.h>
#include <dispatch/dispatch.h>
#include <math.h>
#include <sandbox.h>
#include <servers/bootstrap.h>
#include <signal.h>
#include <spawn.h>

#include "../src/menubar/status-pixels.h"
#include "../src/menubar/status-transport.h"
#include "../src/menubar/owner-ctl.h"

extern char **environ;

static struct mkd_status_owner *owner;
static struct mkd_status_host *host;
static IOSurfaceRef surface, current[2];
static pid_t child;
static int inputfd, outputfd, blockfd, syncfd, rejected, restarting;
static unsigned bindings, frames, metadata, popupmsgs, recoveries, layoutsent,
	layoutreceived;
static unsigned hostrecoveries, framerecoveries, hostepoch, ownerbindings,
	ownerstarts, offers, retrycalls;
static mach_port_t returnedcontrol, offeredhost, pixels, retiredhost;
static char ownername[128], service[128];
static dispatch_source_t pixelsource;
static dispatch_block_t pixelhandler;
static const char *program;
static struct mkd_status_retry pixelretry;

#define transfer test_fd_transfer

static void
require(int value, const char *message)
{
	if (value)
		return;
	fprintf(stderr, "status-transport: %s\n", message);
	if (child > 0 && waitpid(child, NULL, WNOHANG) == 0) {
		kill(child, SIGKILL);
		while (waitpid(child, NULL, 0) < 0 && errno == EINTR)
			;
	}
	exit(1);
}

static void
drain_main_mark(void *ctx)
{
	*(int *)ctx = 1;
}

static void
drain_main_queue(void)
{
	int done = 0;

	dispatch_async_f(dispatch_get_main_queue(), &done, drain_main_mark);
	while (!done)
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.005, true);
}

static void
retrychanged(void)
{
	++retrycalls;
}

static void
retrycancelled(void)
{
	require(0, "cancelled pixel retry ran in a replacement session");
}

static void bindowner(void);
static void restartwhenready(void);

/* Exhaustive 256x256 highlight gamma formula & monotonicity proof plus
 * Mach packet, IOSurface, publish suppression, and send-right conservation. */
static void
check_pixels(void)
{
	static unsigned char rowbuf[256 * 4];
	static unsigned char prevrow[256];
	IOSurfaceRef a, b, received, current_s = NULL, candidate;
	mach_port_t port, control, returned, exported, cached;
	union {
		mach_msg_header_t header;
		unsigned char bytes[256];
	} message;
	struct MkdStatusPixels *frame;
	unsigned i, a_val, c_val;
	pid_t owner_pid;
	uint64_t identity;
	mach_port_urefs_t before, after, host_before, host_after;
	mach_port_type_t type;
	int published;
	size_t x, y, stride;
	unsigned char *base;

	/* Exhaustive 256 x 256 (channel x alpha) highlight proof:
	 * exact icon.frag gamma formula, alpha preservation, non-decreasing
	 * monotonicity in both channel and alpha, and RGB vs gray parity. */
	for (a_val = 0; a_val < 256; a_val++) {
		double e = 1.0 / (2.0 * fmax(0.25, 0.7 * a_val / 255.0) + 0.5);
		unsigned char prev_c = 0;

		/* Grayscale path (p[0] == p[1] == p[2]). */
		for (c_val = 0; c_val < 256; c_val++) {
			rowbuf[c_val * 4 + 0] = (unsigned char)c_val;
			rowbuf[c_val * 4 + 1] = (unsigned char)c_val;
			rowbuf[c_val * 4 + 2] = (unsigned char)c_val;
			rowbuf[c_val * 4 + 3] = (unsigned char)a_val;
		}
		mkd_status_pixels_highlight(rowbuf, sizeof(rowbuf), 256, 1);
		for (c_val = 0; c_val < 256; c_val++) {
			unsigned char want = (unsigned char)lround(
				fmin(1.0, pow(c_val / 255.0, e)) * 255.0);
			unsigned char got = rowbuf[c_val * 4 + 0];

			require(got == want && rowbuf[c_val * 4 + 1] == want &&
			                rowbuf[c_val * 4 + 2] == want &&
			                rowbuf[c_val * 4 + 3] ==
			                        (unsigned char)a_val,
			        "gray highlight formula or alpha mismatch");
			require(got >= prev_c && got >= (unsigned char)c_val,
			        "highlight channel monotonicity violated");
			if (a_val > 0)
				require(got >= prevrow[c_val],
				        "highlight alpha monotonicity "
				        "violated");
			prev_c = got;
			prevrow[c_val] = got;
		}
		require(rowbuf[0] == 0 && rowbuf[255 * 4] == 255,
		        "highlight endpoints 0/255 not preserved");

		/* Non-grayscale path (distinct RGB channels). */
		for (c_val = 0; c_val < 256; c_val++) {
			rowbuf[c_val * 4 + 0] = (unsigned char)c_val;
			rowbuf[c_val * 4 + 1] =
				(unsigned char)((c_val + 85) & 255);
			rowbuf[c_val * 4 + 2] =
				(unsigned char)((c_val + 170) & 255);
			rowbuf[c_val * 4 + 3] = (unsigned char)a_val;
		}
		mkd_status_pixels_highlight(rowbuf, sizeof(rowbuf), 256, 1);
		for (c_val = 0; c_val < 256; c_val++) {
			require(rowbuf[c_val * 4 + 0] == prevrow[c_val] &&
			                rowbuf[c_val * 4 + 1] ==
			                        prevrow[(c_val + 85) & 255] &&
			                rowbuf[c_val * 4 + 2] ==
			                        prevrow[(c_val + 170) & 255] &&
			                rowbuf[c_val * 4 + 3] ==
			                        (unsigned char)a_val,
			        "rgb highlight diverged from gray lut");
		}
	}

	require(!mkd_status_pixels_create(0, 7) &&
	                !mkd_status_pixels_create(7, 0),
	        "zero-dimension surface rejected");
	a = mkd_status_pixels_create(11, 7);
	b = mkd_status_pixels_create(11, 7);
	require(a && b, "pixels create");
	require(IOSurfaceGetWidth(a) == 11 && IOSurfaceGetHeight(a) == 7 &&
	                IOSurfaceGetPixelFormat(a) == 0x42475241,
	        "surface geometry and pixel format");
	require(IOSurfaceLock(b, 0, NULL) == kIOReturnSuccess, "lock b");
	base = IOSurfaceGetBaseAddress(b);
	stride = IOSurfaceGetBytesPerRow(b);
	memset(base, 0, stride * 7);
	for (y = 0; y < 7; y++)
		for (x = 0; x < 11; x++)
			base[y * stride + x * 4] =
				base[y * stride + x * 4 + 3] = 255;
	require(IOSurfaceUnlock(b, 0, NULL) == kIOReturnSuccess, "unlock b");

	port = test_mach_alloc_recv(1);
	require(mkd_status_send_pixels(port, 987, b, MACH_PORT_NULL) ==
	                MACH_MSG_SUCCESS,
	        "send legacy packet");
	CFRelease(b);
	require(mach_msg(&message.header, MACH_RCV_MSG | MACH_RCV_TIMEOUT, 0,
	                 sizeof(message), port, 1000,
	                 MACH_PORT_NULL) == MACH_MSG_SUCCESS,
	        "recv legacy packet");
	frame = (struct MkdStatusPixels *)&message;
	require(message.header.msgh_id == MKD_STATUS_PIXELS &&
	                message.header.msgh_size == sizeof(*frame) &&
	                (message.header.msgh_bits & MACH_MSGH_BITS_COMPLEX) &&
	                frame->body.msgh_descriptor_count == 1 &&
	                frame->surface.type == MACH_MSG_PORT_DESCRIPTOR &&
	                frame->surface.disposition ==
	                        MACH_MSG_TYPE_PORT_SEND &&
	                frame->identity == 987,
	        "legacy packet header and descriptor");
	received = IOSurfaceLookupFromMachPort(frame->surface.name);
	require(received && IOSurfaceGetWidth(received) == 11 &&
	                IOSurfaceGetHeight(received) == 7 &&
	                IOSurfaceGetPixelFormat(received) == 0x42475241,
	        "received legacy IOSurface");
	require(IOSurfaceLock(received, kIOSurfaceLockReadOnly, NULL) ==
	                kIOReturnSuccess,
	        "lock received");
	require(((unsigned char *)IOSurfaceGetBaseAddress(received))[0] ==
	                        255 &&
	                ((unsigned char *)IOSurfaceGetBaseAddress(
				received))[3] == 255,
	        "received legacy pixel content");
	require(IOSurfaceUnlock(received, kIOSurfaceLockReadOnly, NULL) ==
	                kIOReturnSuccess,
	        "unlock received");
	CFRelease(received);
	mach_msg_destroy(&message.header);

	require(mkd_status_send_pixels(port, 1128, a, MACH_PORT_NULL) ==
	                MACH_MSG_SUCCESS,
	        "send a");
	require(mkd_status_receive_pixels(port, 1000, &owner_pid, &identity,
	                                  &received, NULL) == KERN_SUCCESS &&
	                owner_pid == getpid() && identity == 1128 &&
	                received &&
	                IOSurfaceGetID(received) == IOSurfaceGetID(a),
	        "receive a");
	CFRelease(received);

	control = test_mach_alloc_recv(0);
	require(mkd_status_send_pixels(port, 1129, a, control) == KERN_SUCCESS,
	        "send with control");
	require(mkd_status_receive_pixels(port, 1000, &owner_pid, &identity,
	                                  &received,
	                                  &returned) == KERN_SUCCESS &&
	                owner_pid == getpid() && identity == 1129 &&
	                returned == control,
	        "receive with control");
	require(mach_port_get_refs(mach_task_self(), control,
	                           MACH_PORT_RIGHT_SEND,
	                           &after) == KERN_SUCCESS &&
	                after == 1,
	        "control send right count == 1");
	require(mach_port_deallocate(mach_task_self(), returned) ==
	                KERN_SUCCESS,
	        "deallocate returned control");
	CFRelease(received);

	require(mkd_status_send_pixels(port, 1130, a, control) == KERN_SUCCESS,
	        "send control discarded");
	require(mkd_status_receive_pixels(port, 1000, &owner_pid, &identity,
	                                  &received, NULL) == KERN_SUCCESS,
	        "receive discarding control");
	require(mach_port_type(mach_task_self(), control, &type) ==
	                        KERN_SUCCESS &&
	                type == MACH_PORT_TYPE_RECEIVE,
	        "discarded control send right cleaned");
	require(mkd_status_send_pixels(MACH_PORT_NULL, 2, a, control) ==
	                MACH_SEND_INVALID_DEST,
	        "send to null dest");
	require(mach_port_type(mach_task_self(), control, &type) ==
	                        KERN_SUCCESS &&
	                type == MACH_PORT_TYPE_RECEIVE,
	        "failed send did not leak control send right");
	require(mkd_status_send_pixels(port, 2, a, MACH_PORT_DEAD) ==
	                KERN_INVALID_RIGHT,
	        "send with dead control");
	CFRelease(received);
	require(mkd_status_receive_pixels(port, 0, &owner_pid, &identity,
	                                  &received,
	                                  NULL) == MACH_RCV_TIMED_OUT,
	        "empty port times out");

	require(mach_port_mod_refs(mach_task_self(), port,
	                           MACH_PORT_RIGHT_SEND, 1) == KERN_SUCCESS,
	        "dup port send right");
	cached = port;
	require(mkd_status_publish_pixels("unused", &cached, 1128, a,
	                                  &current_s,
	                                  &published) == KERN_SUCCESS &&
	                published == 1 && current_s == a,
	        "initial publish");
	require(mkd_status_publish_pixels_to(MACH_PORT_NULL, control, 1128, a,
	                                     &current_s, &published) ==
	                        MACH_SEND_INVALID_DEST &&
	                !published && current_s == a,
	        "publish_to null dest preserves current");
	require(mkd_status_publish_pixels_to(port, MACH_PORT_DEAD, 1128, a,
	                                     &current_s, &published) ==
	                        KERN_INVALID_RIGHT &&
	                !published && current_s == a,
	        "publish_to dead control preserves current");
	require(mkd_status_receive_pixels(port, 1000, &owner_pid, &identity,
	                                  &received, NULL) == KERN_SUCCESS,
	        "recv initial publish");
	CFRelease(received);
	require(mkd_status_publish_pixels("unused", &cached, 1128, a,
	                                  &current_s,
	                                  &published) == KERN_SUCCESS &&
	                published == 0 && current_s == a,
	        "unchanged publish suppressed");

	candidate = mkd_status_pixels_create(11, 7);
	require(candidate && mkd_status_receive_pixels(
				     port, 0, &owner_pid, &identity, &received,
				     NULL) == MACH_RCV_TIMED_OUT,
	        "suppressed publish queued nothing");
	require(mkd_status_publish_pixels("unused", &cached, 1128, candidate,
	                                  &current_s,
	                                  &published) == KERN_SUCCESS &&
	                published == 1 && current_s == candidate,
	        "candidate publish");
	require(mkd_status_receive_pixels(port, 1000, &owner_pid, &identity,
	                                  &received, NULL) == KERN_SUCCESS,
	        "recv candidate");
	CFRelease(received);

	test_mach_set_qlimit(port, 1);
	exported = IOSurfaceCreateMachPort(a);
	require(MACH_PORT_VALID(exported), "export a");
	require(mach_port_get_refs(mach_task_self(), exported,
	                           MACH_PORT_RIGHT_SEND,
	                           &before) == KERN_SUCCESS,
	        "exported refs before");
	require(mach_port_get_refs(mach_task_self(), port,
	                           MACH_PORT_RIGHT_SEND,
	                           &host_before) == KERN_SUCCESS,
	        "host refs before");
	require(mkd_status_send_pixels(port, 1, a, MACH_PORT_NULL) ==
	                MACH_MSG_SUCCESS,
	        "fill qlimit=1");
	require(mkd_status_publish_pixels("unused", &cached, 1128, a,
	                                  &current_s,
	                                  &published) == MACH_SEND_TIMED_OUT &&
	                published == 0 && current_s == candidate,
	        "full queue publish times out");
	require(mkd_status_publish_pixels_to(port, control, 1128, a,
	                                     &current_s, &published) ==
	                        MACH_SEND_TIMED_OUT &&
	                !published && current_s == candidate,
	        "full queue publish_to times out");
	require(mkd_status_receive_pixels(port, 1000, &owner_pid, &identity,
	                                  &received, NULL) == KERN_SUCCESS,
	        "drain qlimit=1");
	CFRelease(received);
	require(mkd_status_publish_pixels_to(port, control, 1128, a,
	                                     &current_s,
	                                     &published) == KERN_SUCCESS &&
	                published && current_s == a,
	        "publish_to succeeds after drain");
	require(mkd_status_receive_pixels(port, 1000, &owner_pid, &identity,
	                                  &received,
	                                  &returned) == KERN_SUCCESS &&
	                returned == control && identity == 1128,
	        "recv after drain");
	CFRelease(received);
	require(mach_port_deallocate(mach_task_self(), returned) ==
	                KERN_SUCCESS,
	        "deallocate returned");
	require(mkd_status_send_pixels(port, 1, a, MACH_PORT_NULL) ==
	                MACH_MSG_SUCCESS,
	        "refill qlimit=1");
	for (i = 0; i < 8; i++)
		require(mkd_status_send_pixels(port, 2, a, control) ==
		                MACH_SEND_TIMED_OUT,
		        "repeated full-queue timeout");
	require(mach_port_type(mach_task_self(), control, &type) ==
	                        KERN_SUCCESS &&
	                type == MACH_PORT_TYPE_RECEIVE,
	        "repeated timeouts conserved control rights");
	require(mkd_status_receive_pixels(MACH_PORT_NULL, 0, &owner_pid,
	                                  &identity, &received,
	                                  &returned) != KERN_SUCCESS,
	        "recv from null port fails");
	require(!owner_pid && !identity && !received &&
	                returned == MACH_PORT_NULL,
	        "failed recv zeroes outputs");
	require(mkd_status_send_pixels(MACH_PORT_NULL, 2, a, MACH_PORT_NULL) ==
	                MACH_SEND_INVALID_DEST,
	        "send to null port fails");
	require(mach_port_get_refs(mach_task_self(), exported,
	                           MACH_PORT_RIGHT_SEND,
	                           &after) == KERN_SUCCESS &&
	                before == after,
	        "IOSurface Mach send-right refcount conserved");
	require(mach_port_get_refs(mach_task_self(), port,
	                           MACH_PORT_RIGHT_SEND,
	                           &host_after) == KERN_SUCCESS &&
	                host_before == host_after,
	        "host port send-right refcount conserved");
	require(mach_port_deallocate(mach_task_self(), exported) ==
	                KERN_SUCCESS,
	        "deallocate exported");
	require(mach_port_deallocate(mach_task_self(), cached) == KERN_SUCCESS,
	        "deallocate cached");
	CFRelease(current_s);
	CFRelease(candidate);
	CFRelease(a);
	require(mkd_status_pixels_close(port) == KERN_SUCCESS, "close port");
	require(mach_port_mod_refs(mach_task_self(), control,
	                           MACH_PORT_RIGHT_RECEIVE,
	                           -1) == KERN_SUCCESS,
	        "close control");
}

static void
startowner(void)
{
	int tochild[2], fromchild[2], toblock[2], fromsync[2], ready;
	char readarg[24], writearg[24], blockarg[24], syncarg[24];
	char *args[9];
	posix_spawn_file_actions_t actions;

	++ownerstarts;
	bindings = frames = metadata = popupmsgs = recoveries = layoutsent =
		hostrecoveries = framerecoveries = rejected = 0;
	require(pipe(tochild) == 0 && pipe(fromchild) == 0 &&
	                pipe(toblock) == 0 && pipe(fromsync) == 0,
	        "fixture pipes");
	snprintf(readarg, sizeof(readarg), "%d", tochild[0]);
	snprintf(writearg, sizeof(writearg), "%d", fromchild[1]);
	snprintf(blockarg, sizeof(blockarg), "%d", toblock[0]);
	snprintf(syncarg, sizeof(syncarg), "%d", fromsync[1]);
	args[0] = (char *)program;
	args[1] = "--owner";
	args[2] = readarg;
	args[3] = writearg;
	args[4] = service;
	args[5] = ownerstarts == 1 ? "named" : "strict";
	args[6] = blockarg;
	args[7] = syncarg;
	args[8] = NULL;
	posix_spawn_file_actions_init(&actions);
	posix_spawn_file_actions_addclose(&actions, tochild[1]);
	posix_spawn_file_actions_addclose(&actions, fromchild[0]);
	posix_spawn_file_actions_addclose(&actions, toblock[1]);
	posix_spawn_file_actions_addclose(&actions, fromsync[0]);
	require(!posix_spawn(&child, program, &actions, NULL, args, environ),
	        "spawn own-process sandbox fixture");
	posix_spawn_file_actions_destroy(&actions);
	close(tochild[0]);
	close(fromchild[1]);
	close(toblock[0]);
	close(fromsync[1]);
	inputfd = fromchild[0];
	outputfd = tochild[1];
	blockfd = toblock[1];
	syncfd = fromsync[0];
	transfer(inputfd, &ready, sizeof(ready), 0);
	require(ready == 1, "sandbox ready");
}

static void
command(const char *verb, const char *argument)
{
	int published, index;
	unsigned i, refused = 0;
	kern_return_t result;
	char tok = 1;

	require(mkd_status_owner_receiving(owner), "capability scope");
	if (!strcmp(verb, "block")) {
		/* Signal ready, then block until host observes queue full. */
		transfer(syncfd, &tok, 1, 1);
		transfer(blockfd, &tok, 1, 0);
		return;
	}
	if (!strcmp(verb, "remote-status-layout")) {
		char count[48];

		if (!strcmp(argument, "queue-layout")) {
			++layoutreceived;
			return;
		}
		require(!strcmp(argument, "geometry-retry"), "layout retry");
		snprintf(count, sizeof(count), "geometry/%u", layoutreceived);
		require(mkd_status_owner_message(owner, "tray", count) ==
		                KERN_SUCCESS,
		        "layout recovery acknowledgement");
		return;
	}
	if (!strcmp(verb, "remote-pixels-retry-all")) {
		require(mkd_status_owner_message(
				owner, "tray", "frame-retry") == KERN_SUCCESS,
		        "frame retry acknowledgement");
		return;
	}
	if (!strcmp(verb, "pressure")) {
		for (i = 0; i < 32; i++) {
			result = mkd_status_owner_message(owner, "tray",
			                                  "pressure");
			if (result == MACH_SEND_TIMED_OUT)
				++refused;
			else
				require(result == KERN_SUCCESS, "send");
		}
		require(refused > 0, "full owner-to-host queue");
		transfer(syncfd, &tok, 1, 1);
		return;
	}
	if (!strcmp(verb, "remote-transport-retry")) {
		result = mkd_status_owner_message(owner, "tray", "recovered");
		require(result == KERN_SUCCESS ||
		                result == MACH_SEND_TIMED_OUT,
		        "retry owner publication after queue pressure");
		return;
	}
	if (!strcmp(verb, "rebind")) {
		require(!mkd_status_owner_bind(
				offeredhost, "invalid.0",
				^(const char *a, const char *b) {
				  command(a, b);
				}),
		        "failed handshake does not replace the live session");
		bindowner();
		return;
	}
	if (!strcmp(verb, "abrupt"))
		_exit(0);
	if (!strcmp(verb, "finish")) {
		mkd_status_owner_stop(owner);
		owner = NULL;
		dispatch_async(dispatch_get_main_queue(), ^{
		  exit(0);
		});
		return;
	}
	if (!strcmp(verb, "remote-pixels-retry")) {
		require(!strcmp(argument, "11"), "rejected frame identity");
		CFRelease(current[0]);
		current[0] = NULL;
		command("remote-layout", "[]");
		return;
	}
	index = !strcmp(verb, "remote-layout") ? 0 : 1;
	require((index ? !strcmp(verb, "remote-input") : 1) &&
	                !strcmp(argument, index ? "77 1 3 4 5 0" : "[]"),
	        "layout/input command and payload preserved");
	require(mkd_status_owner_publish(owner, 11 + index, surface,
	                                 &current[index],
	                                 &published) == KERN_SUCCESS &&
	                published,
	        "capability publication after control");
	require(mkd_status_owner_publish(owner, 11 + index, surface,
	                                 &current[index],
	                                 &published) == KERN_SUCCESS &&
	                !published,
	        "unchanged session frame suppressed");
}

static void
bindowner(void)
{
	struct mkd_status_owner *next;
	mach_port_t offered;
	int result, i, published;

	transfer(inputfd, &offered, sizeof(offered), 0);
	if (ownerbindings == 2) {
		require(!mkd_status_owner_live(owner) &&
		                mkd_status_owner_publish(owner, 11, surface,
		                                         &current[0],
		                                         &published) ==
		                        MACH_SEND_INVALID_DEST &&
		                !published && current[0] == surface,
		        "unchanged pixels cannot suppress dead-host failure");
		require(mkd_status_owner_message(owner, "status", "width") ==
		                MACH_SEND_INVALID_DEST,
		        "dead host refuses metadata");
	}
	next = mkd_status_owner_bind(
		offered, ownername, ^(const char *verb, const char *argument) {
		  command(verb, argument);
		});
	result = next != NULL;
	if (next) {
		++ownerbindings;
		mkd_status_owner_stop(owner);
		owner = next;
		offeredhost = offered;
		for (i = 0; i < 2; i++) {
			if (current[i])
				CFRelease(current[i]);
			current[i] = NULL;
		}
		require(mkd_status_owner_message(owner, "status", "width") ==
		                        KERN_SUCCESS &&
		                mkd_status_owner_message(owner, "tray",
		                                         "metadata") ==
		                        KERN_SUCCESS &&
		                mkd_status_owner_message(owner, "popup",
		                                         "open") ==
		                        KERN_SUCCESS,
		        "direct owner width/metadata/popup");
	}
	transfer(outputfd, &result, sizeof(result), 1);
	require(result, "owner capability handshake");
}

static int
runowner(int argc, char **argv)
{
	mach_port_t reserved;
	unsigned i;
	int ready = 1, result;
	const char *profile;
	char *error = NULL;

	require(argc == 8, "owner arguments");
	inputfd = atoi(argv[2]);
	outputfd = atoi(argv[3]);
	blockfd = atoi(argv[6]);
	syncfd = atoi(argv[7]);
	for (i = 0; i < 512; i++)
		require(mach_port_allocate(mach_task_self(),
		                           MACH_PORT_RIGHT_RECEIVE,
		                           &reserved) == KERN_SUCCESS,
		        "occupied low port names");
	snprintf(ownername, sizeof(ownername), "org.makde.fixture.%d",
	         getpid());
	surface = mkd_status_pixels_create(4, 4);
	require(surface != NULL &&
	                IOSurfaceLock(surface, 0, NULL) == kIOReturnSuccess,
	        "owner surface");
	memset(IOSurfaceGetBaseAddress(surface), 0xff,
	       IOSurfaceGetBytesPerRow(surface) * IOSurfaceGetHeight(surface));
	require(IOSurfaceUnlock(surface, 0, NULL) == kIOReturnSuccess,
	        "owner surface unlock");
	profile = !strcmp(argv[5], "strict") ?
	                  "(version 1)(deny default)(allow file-read* "
	                  "file-write*)" :
	                  "(version 1)(allow default)(deny mach-lookup)"
	                  "(deny mach-register)";
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
	result = sandbox_init(profile, 0, &error);
	if (error) {
		fprintf(stderr, "sandbox profile: %s\n", error);
		sandbox_free_error(error);
	}
#pragma clang diagnostic pop
	require(!result && !mkd_status_pixels_available(argv[4]) &&
	                mkd_status_pixels_listen(argv[4], &reserved) ==
	                        BOOTSTRAP_NOT_PRIVILEGED &&
	                !reserved,
	        "sandbox profile applied and lookup/registration denied");
	transfer(outputfd, &ready, sizeof(ready), 1);
	bindowner();
	CFRunLoopRun();
	return 0;
}

static void
poll_main(uint64_t delay_ms, int (^ready)(void), void (^done)(void))
{
	if (!ready()) {
		dispatch_after(
			dispatch_time(DISPATCH_TIME_NOW,
			              (int64_t)delay_ms * NSEC_PER_MSEC),
			dispatch_get_main_queue(), ^{
			  poll_main(delay_ms, ready, done);
			});
		return;
	}
	done();
}

static void
offer(void)
{
	++offers;
	dispatch_async(dispatch_get_global_queue(QOS_CLASS_DEFAULT, 0), ^{
	  kern_return_t result = mkd_status_offer(
		  child, service,
		  ^int(mach_port_t port, task_t task, int *owned) {
		    int accepted;
		    (void)owned;
		    (void)task;
		    transfer(outputfd, &port, sizeof(port), 1);
		    transfer(inputfd, &accepted, sizeof(accepted), 0);
		    return accepted;
		  });
	  if (result != KERN_SUCCESS)
		  fprintf(stderr, "status offer: %s (%d)\n",
			  mach_error_string(result), result);
	  require(result == KERN_SUCCESS, "task-inserted offer");
	  dispatch_async(dispatch_get_main_queue(), ^{
	    --offers;
	  });
	});
}

static void
rebindwhenready(void)
{
	poll_main(
		1,
		^int {
		  return hostrecoveries && framerecoveries;
		},
		^{
		  require(mkd_status_host_command(host, ownername, "rebind",
		                                  "") == 1,
		          "rebind after control recovery");
		  offer();
		});
}

static void
pressurehost(void)
{
	poll_main(
		1,
		^int {
		  return recoveries != 0;
		},
		^{
		  unsigned i, failed = 0;
		  char tok = 1;

		  require(mkd_status_host_command(host, ownername, "block",
		                                  "") == 1,
		          "block receiver");
		  /* Wait until owner enters block handler before saturating.
		   */
		  transfer(syncfd, &tok, 1, 0);
		  for (i = 0; i < 32; i++) {
			  if (mkd_status_host_command_pid(
				      host, child, "remote-status-layout",
				      "queue-layout") == 1)
				  ++layoutsent;
			  else
				  ++failed;
		  }
		  require(failed > 0 &&
		                  !mkd_status_host_retry(host, child,
		                                         returnedcontrol, 11),
		          "full host-to-owner queue and defer frame "
		          "rejection");
		  /* Immediately unblock owner via 1-byte pipe. */
		  transfer(blockfd, &tok, 1, 1);
		  rebindwhenready();
		});
}

static void
ownerfinished(void)
{
	poll_main(
		1,
		^int {
		  return !offers;
		},
		^{
		  require(metadata == 6 && popupmsgs == 3,
		          "owner metadata and popup stream");
		  if (ownerstarts == 2) {
			  require(!mkd_status_host_accepts(host, child,
			                                   returnedcontrol),
			          "exited owner rejected by accepts");
			  require(!mkd_status_host_has_pid(host, child) &&
			                  !mkd_status_host_has(host,
			                                       ownername),
			          "exited owner rejected by liveness");
			  require(!mkd_status_host_retry(host, child,
			                                 returnedcontrol, 11),
			          "exited owner rejected by retry");
			  require(mkd_status_host_command(host, ownername,
			                                  "remote-input",
			                                  "") == 0,
			          "exited owner rejected by command");
		  }
		  mach_port_deallocate(mach_task_self(), returnedcontrol);
		  returnedcontrol = MACH_PORT_NULL;
		  mkd_status_host_forget(host, child);
		  require(mkd_status_host_command(host, ownername,
		                                  "remote-input", "") == -1,
		          "endpoint absent");
		  close(inputfd);
		  close(outputfd);
		  close(blockfd);
		  close(syncfd);
		  if (ownerstarts < 2) {
			  startowner();
			  offer();
			  return;
		  }
		  mkd_status_host_stop(host);
		  dispatch_source_cancel(pixelsource);
		  Block_release(pixelhandler);
		  dispatch_async(dispatch_get_main_queue(), ^{
		    require(retrycalls == 1, "coalesced local pixel retry");
		    puts("PASS: two sandbox profiles, "
			 "control/pixel restart, publisher "
			 "restart and bidirectional queue "
			 "recovery");
		    exit(0);
		  });
		});
}

static void
finish(void)
{
	require(mkd_status_host_command(host, ownername,
	                                ownerstarts == 2 ? "abrupt" : "finish",
	                                "") == 1,
	        "finish fixture owner");
	dispatch_async(dispatch_get_global_queue(QOS_CLASS_DEFAULT, 0), ^{
	  require(test_wait_pid(child) == 0, "owner clean exit");
	  dispatch_async(dispatch_get_main_queue(), ^{
	    ownerfinished();
	  });
	});
}

static struct mkd_status_host *
starthost(mach_port_t pixel_port)
{
	unsigned epoch = ++hostepoch;

	return mkd_status_host_start(
		service, pixel_port,
		^(pid_t pid, const char *name) {
		  require(epoch == hostepoch && pid == child,
		          "authenticated owner PID");
		  snprintf(ownername, sizeof(ownername), "%s", name);
		  ++bindings;
		  require(mkd_status_host_command_pid(
				  host, pid, "remote-layout", "[]") == 1 &&
		                  mkd_status_host_command(host, name,
		                                          "remote-input",
		                                          "77 1 3 4 5 0") == 1,
		          "direct layout and input delivery");
		},
		^(pid_t pid, const char *verb, const char *argument) {
		  require(epoch == hostepoch && pid == child,
		          "authenticated metadata owner");
		  if (!strcmp(verb, "retry")) {
			  require(!strcmp(argument, ownername), "endpoint");
			  mkd_status_host_command_pid(host, pid,
			                              "remote-status-layout",
			                              "geometry-retry");
			  return;
		  }
		  if (!strcmp(verb, "tray") &&
		      !strncmp(argument, "geometry/", 9)) {
			  require(strtoul(argument + 9, NULL, 10) ==
			                  layoutsent,
			          "failed control messages not replayed");
			  ++hostrecoveries;
			  return;
		  }
		  if (!strcmp(verb, "tray") &&
		      !strcmp(argument, "frame-retry")) {
			  ++framerecoveries;
			  return;
		  }
		  if (!strcmp(verb, "tray") && !strcmp(argument, "pressure"))
			  return;
		  if (!strcmp(verb, "tray") &&
		      !strcmp(argument, "recovered")) {
			  ++recoveries;
			  return;
		  }
		  if (!strcmp(verb, "popup") && !strcmp(argument, "open")) {
			  ++popupmsgs;
			  return;
		  }
		  require((!strcmp(verb, "status") &&
		           !strcmp(argument, "width")) ||
		                  (!strcmp(verb, "tray") &&
		                   !strcmp(argument, "metadata")),
		          "direct owner metadata payload");
		  ++metadata;
		});
}

static void
startpixels(void)
{
	mach_port_t port = test_mach_alloc_recv(1);
	dispatch_source_t source =
		dispatch_source_create(DISPATCH_SOURCE_TYPE_MACH_RECV, port, 0,
		                       dispatch_get_main_queue());

	require(source != NULL, "pixel event source");
	pixels = port;
	pixelsource = source;
	dispatch_source_set_event_handler(source, pixelhandler);
	dispatch_source_set_cancel_handler(source, ^{
	  require(mkd_status_pixels_close(port) == KERN_SUCCESS,
		  "retire pixel receive and send rights");
	  dispatch_release(source);
	  if (restarting) {
		  restarting = 0;
		  restartwhenready();
	  }
	});
	dispatch_resume(source);
}

static void
restartwhenready(void)
{
	poll_main(
		1,
		^int {
		  mach_port_type_t type;
		  require(mach_port_type(mach_task_self(), retiredhost,
		                         &type) == KERN_SUCCESS,
		          "inspect retired control capability");
		  if (type & MACH_PORT_TYPE_SEND)
			  return 0;
		  require(type & MACH_PORT_TYPE_DEAD_NAME,
		          "retired control is dead");
		  return 1;
		},
		^{
		  mach_port_deallocate(mach_task_self(), retiredhost);
		  retiredhost = MACH_PORT_NULL;
		  startpixels();
		  host = starthost(pixels);
		  require(host != NULL, "same-service replacement host");
		  offer();
		});
}

static void
offerlifetime(void)
{
	mach_port_t capability, dead;
	__block mach_port_t delayed = MACH_PORT_NULL;
	mach_port_urefs_t before, after, dead_before, dead_after;

	require(bootstrap_look_up(bootstrap_port, service, &capability) ==
	                        KERN_SUCCESS &&
	                mach_port_get_refs(mach_task_self(), capability,
	                                   MACH_PORT_RIGHT_SEND,
	                                   &before) == KERN_SUCCESS,
	        "inspect offer lifetime");
	require(mkd_status_offer(
			getpid(), service,
			^int(mach_port_t port, task_t task, int *owned) {
			  (void)owned;
			  (void)task;
			  delayed = port;
			  return -1;
			}) == KERN_FAILURE,
	        "unconfirmed offer fails");
	require(delayed == capability &&
	                mach_port_get_refs(mach_task_self(), delayed,
	                                   MACH_PORT_RIGHT_SEND,
	                                   &after) == KERN_SUCCESS &&
	                after == before + 1,
	        "delayed target retains its offered name");
	mach_port_deallocate(mach_task_self(), delayed);
	require(mach_port_get_refs(mach_task_self(), capability,
	                           MACH_PORT_RIGHT_SEND,
	                           &after) == KERN_SUCCESS &&
	                after == before,
	        "delayed deallocate restored exact send-right count");
	require(mkd_status_offer(
			getpid(), service,
			^int(mach_port_t port, task_t task, int *owned) {
			  (void)port;
			  (void)owned;
			  (void)task;
			  return 0;
			}) == KERN_FAILURE,
	        "completed rejection fails");
	require(mach_port_get_refs(mach_task_self(), capability,
	                           MACH_PORT_RIGHT_SEND,
	                           &after) == KERN_SUCCESS &&
	                after == before,
	        "completed rejection releases its offered reference");
	require(mkd_status_offer(
			getpid(), service,
			^int(mach_port_t port, task_t task, int *owned) {
			  pid_t target = 0;
			  require(pid_for_task(task, &target) ==
			                          KERN_SUCCESS &&
			                  target == getpid(),
			          "callback borrows the original task");
			  *owned = 1;
			  delayed = port;
			  return 1;
			}) == KERN_SUCCESS,
	        "completion-owned offer succeeds");
	require(mach_port_get_refs(mach_task_self(), capability,
	                           MACH_PORT_RIGHT_SEND,
	                           &after) == KERN_SUCCESS &&
	                after == before + 1,
	        "completion owner retains exactly one offered reference");
	mach_port_deallocate(mach_task_self(), delayed);
	require(mkd_status_offer(
			getpid(), service,
			^int(mach_port_t port, task_t task, int *owned) {
			  (void)task;
			  *owned = 1;
			  mach_port_deallocate(mach_task_self(), port);
			  return 0;
			}) == KERN_FAILURE,
	        "completed owner can reject the offer");
	require(mach_port_get_refs(mach_task_self(), capability,
	                           MACH_PORT_RIGHT_SEND,
	                           &after) == KERN_SUCCESS &&
	                after == before,
	        "controller does not release a completion-owned ref twice");
	mach_port_deallocate(mach_task_self(), capability);

	require(mach_port_allocate(mach_task_self(), MACH_PORT_RIGHT_DEAD_NAME,
	                           &dead) == KERN_SUCCESS &&
	                mach_port_get_refs(mach_task_self(), dead,
	                                   MACH_PORT_RIGHT_DEAD_NAME,
	                                   &dead_before) == KERN_SUCCESS &&
	                !mkd_status_owner_bind(
				dead, "invalid.dead",
				^(const char *v, const char *a) {
				  (void)v;
				  (void)a;
				}) &&
	                mach_port_get_refs(mach_task_self(), dead,
	                                   MACH_PORT_RIGHT_DEAD_NAME,
	                                   &dead_after) == KERN_SUCCESS &&
	                dead_before == dead_after,
	        "dead capability is rejected with refcount conserved");
	mach_port_deallocate(mach_task_self(), dead);
}

static struct mkd_status_host *trk_host;
static char trk_name[128];
static int trk_nested, trk_received;
static double trk_sent, trk_latency;
static CFStringRef trk_mode;

static void
trk_send_second(CFRunLoopTimerRef timer, void *info)
{
	(void)timer;
	(void)info;
	trk_sent = CFAbsoluteTimeGetCurrent();
	require(mkd_status_host_command(trk_host, trk_name, "switch", "") == 1,
	        "tracking switch command");
}

static int
trk_done(void *ctx)
{
	(void)ctx;
	return trk_received != 0;
}

static void
check_tracking_input(void)
{
	char svc[128], pix[128];
	mach_port_t port = MACH_PORT_NULL, px;
	struct mkd_status_owner *ow;
	CFRunLoopTimerContext ctx = { 0 };
	CFStringRef modes[] = { kCFRunLoopDefaultMode,
	                        CFSTR("NSEventTrackingRunLoopMode"),
	                        CFSTR("NSModalPanelRunLoopMode") };
	unsigned i;

	snprintf(svc, sizeof(svc), "org.makde.tracking.%d", getpid());
	snprintf(pix, sizeof(pix), "%s.pixels", svc);
	snprintf(trk_name, sizeof(trk_name), "org.makde.owner.%d", getpid());
	require(mkd_status_pixels_listen(pix, &px) == KERN_SUCCESS,
	        "tracking pixels");
	trk_host = mkd_status_host_start(
		svc, px,
		^(pid_t pid, const char *n) {
		  (void)pid;
		  (void)n;
		},
		^(pid_t pid, const char *a, const char *b) {
		  (void)pid;
		  (void)a;
		  (void)b;
		});
	require(trk_host && bootstrap_look_up(bootstrap_port, svc, &port) ==
	                            KERN_SUCCESS,
	        "tracking host");
	ow = mkd_status_owner_bind(
		port, trk_name, ^(const char *cmd, const char *arg) {
		  CFAbsoluteTime until;
		  (void)arg;
		  if (!strcmp(cmd, "switch")) {
			  trk_latency = CFAbsoluteTimeGetCurrent() - trk_sent;
			  trk_received = trk_nested ? 1 : 2;
			  return;
		  }
		  require(!strcmp(cmd, "track"), "tracking verb");
		  trk_nested = 1;
		  for (until = CFAbsoluteTimeGetCurrent() + .25;
		       !trk_received && CFAbsoluteTimeGetCurrent() < until;)
			  CFRunLoopRunInMode(trk_mode, .005, 0);
		  trk_nested = 0;
		});
	require(ow != NULL, "tracking owner");
	mach_port_deallocate(mach_task_self(), port);
	drain_main_queue();
	for (i = 0; i < TEST_LEN(modes); i++) {
		CFRunLoopTimerRef timer = CFRunLoopTimerCreate(
			NULL, CFAbsoluteTimeGetCurrent() + .005, 0, 0, 0,
			trk_send_second, &ctx);
		trk_mode = modes[i];
		trk_received = 0;
		CFRunLoopAddTimer(CFRunLoopGetMain(), timer, trk_mode);
		require(mkd_status_host_command(trk_host, trk_name, "track",
		                                "") == 1,
		        "tracking start");
		require(test_pump_runloop_until(trk_done, NULL, .5),
		        "tracking delivery");
		CFRunLoopTimerInvalidate(timer);
		CFRelease(timer);
		require(trk_received == 1 && trk_latency < .1,
		        "delivered during nested tracking");
	}
	mkd_status_owner_stop(ow);
	mkd_status_host_stop(trk_host);
	trk_host = NULL;
	drain_main_queue();
	mkd_status_pixels_close(px);
}

int
main(int argc, char **argv)
{
	unsigned i;

	if (argc > 1 && !strcmp(argv[1], "--owner"))
		return runowner(argc, argv);
	check_tracking_input();
	for (i = 0; i < 1000; i++)
		mkd_status_retry_schedule(&pixelretry, retrycancelled);
	mkd_status_retry_cancel(&pixelretry);
	for (i = 0; i < 1000; i++)
		mkd_status_retry_schedule(&pixelretry, retrychanged);
	snprintf(service, sizeof(service), "org.makde.transport.%d", getpid());
	if (argc > 1 && !strcmp(argv[1], "--own")) {
		check_pixels();
		drain_main_queue();
		require(retrycalls == 1, "coalesced local pixel retry did not "
		                         "fire exactly once");
		pixels = test_mach_alloc_recv(0);
		host = starthost(pixels);
		require(host != NULL, "host capability endpoint");
		offerlifetime();
		mkd_status_host_stop(host);
		host = NULL;
		mkd_status_pixels_close(pixels);
		pixels = MACH_PORT_NULL;
		puts("PASS: status transport tracking, coalesced retry, "
		     "256x256 highlight pixels and Mach refcount "
		     "conservation");
		return 0;
	}
	program = argv[0];
	startowner();
	pixelhandler = Block_copy(^{
	  pid_t pid;
	  uint64_t identity;
	  IOSurfaceRef frame;
	  mach_port_t control;
	  kern_return_t result = mkd_status_receive_pixels(
		  pixels, 0, &pid, &identity, &frame, &control);

	  if (result == MACH_RCV_TIMED_OUT)
		  return;
	  require(result == KERN_SUCCESS && pid == child &&
		          (identity == 11 || identity == 12) &&
		          mkd_status_host_accepts(host, pid, control),
		  "controlled pixels");
	  if (returnedcontrol)
		  mach_port_deallocate(mach_task_self(), returnedcontrol);
	  returnedcontrol = control;
	  require(mach_port_mod_refs(mach_task_self(), control,
		                     MACH_PORT_RIGHT_SEND, 1) == KERN_SUCCESS,
		  "hold control");
	  if (!rejected && identity == 11) {
		  rejected = 1;
		  require(mkd_status_host_retry(host, pid, control, identity),
			  "retry before metadata");
		  mach_port_deallocate(mach_task_self(), control);
		  CFRelease(frame);
		  return;
	  }
	  mach_port_deallocate(mach_task_self(), control);
	  CFRelease(frame);
	  if (++frames == 2) {
		  char tok;

		  require(mkd_status_host_command(host, ownername, "pressure",
			                          "") == 1,
			  "request queue pressure");
		  /* Hold host main queue until owner finishes saturating
		   * owner->host Mach queue and signals syncfd. */
		  transfer(syncfd, &tok, 1, 0);
		  pressurehost();
	  } else if (frames == 4) {
		  unsigned j, failed = 0;

		  require(mkd_status_host_command(host, ownername, "rebind",
			                          "") == 1,
			  "request runtime replacement");
		  for (j = 0; j < 32; j++)
			  if (!mkd_status_host_command_pid(
				      host, child, "remote-status-layout",
				      "queue-layout"))
				  ++failed;
		  require(failed > 0 && bootstrap_look_up(
						bootstrap_port, service,
						&retiredhost) == KERN_SUCCESS,
			  "pending retired retry and hold old host");
		  mkd_status_host_stop(host);
		  host = NULL;
		  restarting = 1;
		  dispatch_source_cancel(pixelsource);
	  } else if (frames == 6) {
		  require(bindings == 3, "runtime and host replacement");
		  finish();
	  }
	});
	startpixels();
	host = starthost(pixels);
	require(host != NULL, "host capability endpoint");
	offerlifetime();
	dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 10 * NSEC_PER_SEC),
	               dispatch_get_main_queue(), ^{
			 require(0, "fixture timeout");
		       });
	offer();
	dispatch_main();
}
