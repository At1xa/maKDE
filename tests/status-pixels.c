#include <CoreGraphics/CoreGraphics.h>
#include <IOSurface/IOSurfaceRef.h>
#include <mach/mach.h>
#include <math.h>
#include <stdint.h>
#include <sandbox.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "../src/menubar/status-pixels.h"

#define CHECK(value) do { \
    if (!(value)) { \
        fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #value); \
        return 1; \
    } \
} while (0)

/*
 * A refused lookup, an absent service and a running one: only the first marks
 * the owner restricted. The child takes the sandbox profile of the stage 2
 * probe, as a sandboxed status owner would.
 */
static int
denial(void)
{
	char name[64];
	mach_port_t service;
	pid_t child;
	int status;

	snprintf(name, sizeof(name), "org.mak4.test.denied.%d",
	    (int)getpid());
	CHECK(!mak4_status_pixels_denied(name));
	CHECK(!mak4_status_pixels_available(name));
	CHECK(mak4_status_pixels_listen(name, &service) == KERN_SUCCESS);
	CHECK(!mak4_status_pixels_denied(name));
	CHECK(mak4_status_pixels_available(name));
	CHECK((child = fork()) >= 0);
	if (!child) {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
		if (sandbox_init("(version 1)(allow default)"
		    "(deny mach-lookup)", 0, NULL))
			_exit(2);
#pragma clang diagnostic pop
		_exit(mak4_status_pixels_denied(name) &&
		    !mak4_status_pixels_available(name) ? 0 : 1);
	}
	CHECK(waitpid(child, &status, 0) == child);
	CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);
	CHECK(mak4_status_pixels_close(service) == KERN_SUCCESS);
	return 0;
}

int
main(void)
{
	IOSurfaceRef a, b, received;
	CGContextRef context;
	mach_port_t port;
	union {
		mach_msg_header_t header;
		unsigned char bytes[256];
	} message;
	struct Mak4StatusPixels *frame;
	unsigned i;
	pid_t owner;
	uint64_t identity;
	mach_port_limits_t limits;
	mach_port_t exported;
	mach_port_urefs_t before, after, host_before, host_after;
	IOSurfaceRef current = NULL, candidate;
	mach_port_t cached;
	mach_port_t control, returned;
	mach_port_type_t type;
	int published;
	unsigned char px[12] = {64, 128, 255, 255, 10, 20, 30, 40, 9, 9, 9, 0};
	double e;
	size_t bytes, allocated, offset;
	unsigned char *base;

	if (denial())
		return 1;
	/* Icon.active is icon.frag's pow per component; alpha stays. */
	mak4_status_pixels_highlight(px, sizeof(px), 3, 1);
	CHECK(px[3] == 255 && px[7] == 40 && px[8] == 9 && px[11] == 0);
	e = 1 / (2 * fmax(0.25, 0.7 * 40 / 255.0) + 0.5);
	CHECK(px[4] == (unsigned char)lround(pow(10 / 255.0, e) * 255));
	e = 1 / (2 * 0.7 + 0.5);
	CHECK(px[0] == (unsigned char)lround(pow(64 / 255.0, e) * 255));
	CHECK(px[2] == 255);
	CHECK(!mak4_status_pixels_create(0, 7));
	CHECK(!mak4_status_pixels_create(7, 0));
	a = mak4_status_pixels_create(11, 7);
	b = mak4_status_pixels_create(11, 7);
	CHECK(a && b);
	CHECK(IOSurfaceGetWidth(a) == 11 && IOSurfaceGetHeight(a) == 7);
	CHECK(IOSurfaceGetPixelFormat(a) == 0x42475241);
	CHECK(IOSurfaceLock(a, 0, NULL) == kIOReturnSuccess);
	base = IOSurfaceGetBaseAddress(a);
	bytes = IOSurfaceGetBytesPerRow(a) * IOSurfaceGetHeight(a);
	allocated = IOSurfaceGetAllocSize(a);
	CHECK(bytes <= allocated);
	memset(base, 0xa5, allocated);
	CHECK(IOSurfaceUnlock(a, 0, NULL) == kIOReturnSuccess);
	context = mak4_status_pixels_lock(a);
	CHECK(context);
	for (offset = 0; offset < bytes; offset++)
		CHECK(base[offset] == 0);
	for (; offset < allocated; offset++)
		CHECK(base[offset] == 0xa5);
	CHECK(mak4_status_pixels_unlock(a, context));
	for (i = 0; i < 2; i++) {
		context = mak4_status_pixels_lock(i ? b : a);
		CHECK(context);
		CGContextSetRGBFillColor(context, 1, 0, 0, 1);
		CGContextFillRect(context, CGRectMake(0, 0, 11, 7));
		CHECK(mak4_status_pixels_unlock(i ? b : a, context));
	}
	CHECK(mak4_status_pixels_equal(a, b) == 1);
	CHECK(mak4_status_pixels_equal(NULL, b) == 0);
	context = mak4_status_pixels_lock(b);
	CHECK(context);
	CGContextSetRGBFillColor(context, 0, 0, 1, 1);
	CGContextFillRect(context, CGRectMake(0, 0, 11, 7));
	CHECK(mak4_status_pixels_unlock(b, context));
	CHECK(mak4_status_pixels_equal(a, b) == 0);
	CHECK(mach_port_allocate(mach_task_self(), MACH_PORT_RIGHT_RECEIVE,
	    &port) == KERN_SUCCESS);
	CHECK(mach_port_insert_right(mach_task_self(), port, port,
	    MACH_MSG_TYPE_MAKE_SEND) == KERN_SUCCESS);
	CHECK(mak4_status_send_pixels(port, 987, b, MACH_PORT_NULL) ==
	    MACH_MSG_SUCCESS);
	CFRelease(b);
	CHECK(mach_msg(&message.header, MACH_RCV_MSG | MACH_RCV_TIMEOUT, 0,
	    sizeof(message), port, 1000, MACH_PORT_NULL) == MACH_MSG_SUCCESS);
	frame = (struct Mak4StatusPixels *)&message;
	CHECK(message.header.msgh_id == MAK4_STATUS_PIXELS);
	CHECK(message.header.msgh_size == sizeof(*frame));
	CHECK(message.header.msgh_bits & MACH_MSGH_BITS_COMPLEX);
	CHECK(frame->body.msgh_descriptor_count == 1);
	CHECK(frame->surface.type == MACH_MSG_PORT_DESCRIPTOR);
	CHECK(frame->surface.disposition == MACH_MSG_TYPE_PORT_SEND);
	CHECK(frame->identity == 987);
	received = IOSurfaceLookupFromMachPort(frame->surface.name);
	CHECK(received);
	CHECK(IOSurfaceGetWidth(received) == 11);
	CHECK(mak4_status_pixels_equal(a, received) == 0);
	CHECK(IOSurfaceLock(received, kIOSurfaceLockReadOnly, NULL) ==
	    kIOReturnSuccess);
	CHECK(((unsigned char *)IOSurfaceGetBaseAddress(received))[0] == 255);
	CHECK(((unsigned char *)IOSurfaceGetBaseAddress(received))[3] == 255);
	CHECK(IOSurfaceUnlock(received, kIOSurfaceLockReadOnly, NULL) ==
	    kIOReturnSuccess);
	CFRelease(received);
	mach_msg_destroy(&message.header);
	CHECK(mak4_status_send_pixels(port, 1128, a, MACH_PORT_NULL) ==
	    MACH_MSG_SUCCESS);
	CHECK(mak4_status_receive_pixels(port, 1000, &owner, &identity,
	    &received, NULL) == KERN_SUCCESS);
	CHECK(owner == getpid() && identity == 1128);
	CHECK(received && mak4_status_pixels_equal(a, received) == 1);
	CFRelease(received);
	CHECK(mach_port_allocate(mach_task_self(), MACH_PORT_RIGHT_RECEIVE,
	    &control) == KERN_SUCCESS);
	CHECK(mak4_status_send_pixels(port, 1129, a, control) == KERN_SUCCESS);
	CHECK(mak4_status_receive_pixels(port, 1000, &owner, &identity,
	    &received, &returned) == KERN_SUCCESS);
	CHECK(owner == getpid() && identity == 1129 && returned == control);
	CHECK(mach_port_get_refs(mach_task_self(), control,
	    MACH_PORT_RIGHT_SEND, &after) == KERN_SUCCESS && after == 1);
	CHECK(mach_port_deallocate(mach_task_self(), returned) ==
	    KERN_SUCCESS);
	CFRelease(received);
	CHECK(mak4_status_send_pixels(port, 1130, a, control) == KERN_SUCCESS);
	CHECK(mak4_status_receive_pixels(port, 1000, &owner, &identity,
	    &received, NULL) == KERN_SUCCESS);
	CHECK(mach_port_type(mach_task_self(), control, &type) ==
	    KERN_SUCCESS);
	CHECK(type == MACH_PORT_TYPE_RECEIVE);
	CHECK(mak4_status_send_pixels(MACH_PORT_NULL, 2, a, control) ==
	    MACH_SEND_INVALID_DEST);
	CHECK(mach_port_type(mach_task_self(), control, &type) ==
	    KERN_SUCCESS);
	CHECK(type == MACH_PORT_TYPE_RECEIVE);
	CHECK(mak4_status_send_pixels(port, 2, a, MACH_PORT_DEAD) ==
	    KERN_INVALID_RIGHT);
	CFRelease(received);
	CHECK(mak4_status_receive_pixels(port, 0, &owner, &identity,
	    &received, NULL) == MACH_RCV_TIMED_OUT);
	CHECK(mach_port_mod_refs(mach_task_self(), port,
	    MACH_PORT_RIGHT_SEND, 1) == KERN_SUCCESS);
	cached = port;
	CHECK(mak4_status_publish_pixels("unused", &cached, 1128, a,
	    &current, &published) == KERN_SUCCESS);
	CHECK(published == 1 && current == a);
	CHECK(mak4_status_pixels_equal(NULL, NULL) == 0);
	CHECK(mak4_status_pixels_equal(a, a) == 1);
	CHECK(mak4_status_publish_pixels_to(MACH_PORT_NULL, control, 1128, a,
	    &current, &published) == MACH_SEND_INVALID_DEST);
	CHECK(!published && current == a);
	CHECK(mak4_status_publish_pixels_to(port, MACH_PORT_DEAD, 1128, a,
	    &current, &published) == KERN_INVALID_RIGHT);
	CHECK(!published && current == a);
	CHECK(mak4_status_receive_pixels(port, 1000, &owner, &identity,
	    &received, NULL) == KERN_SUCCESS);
	CFRelease(received);
	candidate = mak4_status_pixels_create(11, 7);
	CHECK(candidate);
	context = mak4_status_pixels_lock(candidate);
	CHECK(context);
	CGContextSetRGBFillColor(context, 1, 0, 0, 1);
	CGContextFillRect(context, CGRectMake(0, 0, 11, 7));
	CHECK(mak4_status_pixels_unlock(candidate, context));
	CHECK(mak4_status_publish_pixels("unused", &cached, 1128, candidate,
	    &current, &published) == KERN_SUCCESS);
	CHECK(published == 0 && current == a);
	CHECK(mak4_status_receive_pixels(port, 0, &owner, &identity,
	    &received, NULL) == MACH_RCV_TIMED_OUT);
	context = mak4_status_pixels_lock(candidate);
	CHECK(context);
	CGContextSetRGBFillColor(context, 0, 0, 1, 1);
	CGContextFillRect(context, CGRectMake(0, 0, 11, 7));
	CHECK(mak4_status_pixels_unlock(candidate, context));
	CHECK(mak4_status_publish_pixels("unused", &cached, 1128, candidate,
	    &current, &published) == KERN_SUCCESS);
	CHECK(published == 1 && current == candidate);
	CHECK(mak4_status_receive_pixels(port, 1000, &owner, &identity,
	    &received, NULL) == KERN_SUCCESS);
	CFRelease(received);
	limits.mpl_qlimit = 1;
	CHECK(mach_port_set_attributes(mach_task_self(), port,
	    MACH_PORT_LIMITS_INFO, (mach_port_info_t)&limits,
	    MACH_PORT_LIMITS_INFO_COUNT) == KERN_SUCCESS);
	exported = IOSurfaceCreateMachPort(a);
	CHECK(MACH_PORT_VALID(exported));
	CHECK(mach_port_get_refs(mach_task_self(), exported,
	    MACH_PORT_RIGHT_SEND, &before) == KERN_SUCCESS);
	CHECK(mach_port_get_refs(mach_task_self(), port,
	    MACH_PORT_RIGHT_SEND, &host_before) == KERN_SUCCESS);
	CHECK(mak4_status_send_pixels(port, 1, a, MACH_PORT_NULL) ==
	    MACH_MSG_SUCCESS);
	CHECK(mak4_status_publish_pixels("unused", &cached, 1128, a,
	    &current, &published) == MACH_SEND_TIMED_OUT);
	CHECK(published == 0 && current == candidate);
	CHECK(mak4_status_publish_pixels_to(port, control, 1128, a,
	    &current, &published) == MACH_SEND_TIMED_OUT);
	CHECK(!published && current == candidate);
	CHECK(mak4_status_receive_pixels(port, 1000, &owner, &identity,
	    &received, NULL) == KERN_SUCCESS);
	CFRelease(received);
	CHECK(mak4_status_publish_pixels_to(port, control, 1128, a,
	    &current, &published) == KERN_SUCCESS);
	CHECK(published && current == a);
	CHECK(mak4_status_receive_pixels(port, 1000, &owner, &identity,
	    &received, &returned) == KERN_SUCCESS);
	CHECK(returned == control && identity == 1128);
	CFRelease(received);
	CHECK(mach_port_deallocate(mach_task_self(), returned) ==
	    KERN_SUCCESS);
	CHECK(mak4_status_send_pixels(port, 1, a, MACH_PORT_NULL) ==
	    MACH_MSG_SUCCESS);
	for (i = 0; i < 8; i++) {
		kern_return_t result;
		result = mak4_status_send_pixels(port, 2, a, control);
		CHECK(result == MACH_SEND_TIMED_OUT);
	}
	CHECK(mach_port_type(mach_task_self(), control, &type) ==
	    KERN_SUCCESS);
	CHECK(type == MACH_PORT_TYPE_RECEIVE);
	CHECK(mak4_status_receive_pixels(MACH_PORT_NULL, 0, &owner, &identity,
	    &received, &returned) != KERN_SUCCESS);
	CHECK(!owner && !identity && !received && returned == MACH_PORT_NULL);
	CHECK(mak4_status_send_pixels(MACH_PORT_NULL, 2, a, MACH_PORT_NULL) ==
	    MACH_SEND_INVALID_DEST);
	CHECK(mach_port_get_refs(mach_task_self(), exported,
	    MACH_PORT_RIGHT_SEND, &after) == KERN_SUCCESS);
	CHECK(mach_port_get_refs(mach_task_self(), port,
	    MACH_PORT_RIGHT_SEND, &host_after) == KERN_SUCCESS);
	CHECK(before == after && host_before == host_after);
	CHECK(mach_port_deallocate(mach_task_self(), exported) ==
	    KERN_SUCCESS);
	CHECK(mach_port_deallocate(mach_task_self(), cached) == KERN_SUCCESS);
	CFRelease(current);
	CFRelease(candidate);
	CFRelease(a);
	CHECK(mak4_status_pixels_close(port) == KERN_SUCCESS);
	CHECK(mach_port_mod_refs(mach_task_self(), control,
	    MACH_PORT_RIGHT_RECEIVE, -1) == KERN_SUCCESS);
	puts("PASS: C IOSurface pixels, return capabilities, legacy packets, "
	    "failed-send cleanup and queued surface lifetime");
	return 0;
}
