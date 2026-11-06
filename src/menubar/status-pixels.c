#include <CoreGraphics/CoreGraphics.h>
#include <IOSurface/IOSurfaceRef.h>
#include <mach/mach.h>
#include <bsm/libbsm.h>
#include <math.h>
#include <servers/bootstrap.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>

#include "status-pixels.h"

size_t
mak4_status_pixels_row(size_t width, size_t height)
{
	size_t row;

	if (!width || !height || width > UINT32_MAX / 4 || height > UINT32_MAX)
		return 0;
	row = IOSurfaceAlignProperty(kIOSurfaceBytesPerRow, width * 4);
	if (!row || height > INT64_MAX / row || height > SIZE_MAX / row)
		return 0;
	return row;
}

IOSurfaceRef
mak4_status_pixels_create(size_t width, size_t height)
{
	const void *keys[] = {kIOSurfaceWidth, kIOSurfaceHeight,
	    kIOSurfaceBytesPerElement, kIOSurfaceBytesPerRow,
	    kIOSurfaceAllocSize,
	    kIOSurfacePixelFormat};
	int64_t values[6];
	CFNumberRef numbers[6];
	CFDictionaryRef properties;
	IOSurfaceRef surface;
	size_t row, i;

	row = mak4_status_pixels_row(width, height);
	if (!row)
		return NULL;
	values[0] = width;
	values[1] = height;
	values[2] = 4;
	values[3] = row;
	values[4] = row * height;
	values[5] = 0x42475241;
	for (i = 0; i < 6; i++)
		numbers[i] = CFNumberCreate(NULL, kCFNumberSInt64Type,
		    &values[i]);
	properties = CFDictionaryCreate(NULL, keys, (const void **)numbers, 6,
	    &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	surface = IOSurfaceCreate(properties);
	CFRelease(properties);
	for (i = 0; i < 6; i++)
		CFRelease(numbers[i]);
	return surface;
}

CGContextRef
mak4_status_pixels_lock(IOSurfaceRef surface)
{
	CGColorSpaceRef space;
	CGContextRef context;

	if (!surface || IOSurfaceLock(surface, 0, NULL) != kIOReturnSuccess)
		return NULL;
	space = CGColorSpaceCreateDeviceRGB();
	context = CGBitmapContextCreate(IOSurfaceGetBaseAddress(surface),
	    IOSurfaceGetWidth(surface), IOSurfaceGetHeight(surface), 8,
	    IOSurfaceGetBytesPerRow(surface), space,
	    kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little);
	CFRelease(space);
	if (!context) {
		IOSurfaceUnlock(surface, 0, NULL);
		return NULL;
	}
	memset(IOSurfaceGetBaseAddress(surface), 0,
	    IOSurfaceGetBytesPerRow(surface) * IOSurfaceGetHeight(surface));
	return context;
}

int
mak4_status_pixels_unlock(IOSurfaceRef surface, CGContextRef context)
{
	CGContextFlush(context);
	CGContextRelease(context);
	return IOSurfaceUnlock(surface, 0, NULL) == kIOReturnSuccess;
}

int
mak4_status_pixels_equal(IOSurfaceRef a, IOSurfaceRef b)
{
	int equal;
	kern_return_t first, second;

	if (!a || !b)
		return 0;
	if (a == b)
		return 1;
	if (IOSurfaceGetWidth(a) != IOSurfaceGetWidth(b) ||
	    IOSurfaceGetHeight(a) != IOSurfaceGetHeight(b) ||
	    IOSurfaceGetBytesPerRow(a) != IOSurfaceGetBytesPerRow(b))
		return 0;
	if (IOSurfaceLock(a, kIOSurfaceLockReadOnly, NULL) != kIOReturnSuccess)
		return -1;
	second = IOSurfaceLock(b, kIOSurfaceLockReadOnly, NULL);
	if (second != kIOReturnSuccess) {
		IOSurfaceUnlock(a, kIOSurfaceLockReadOnly, NULL);
		return -1;
	}
	equal = !memcmp(IOSurfaceGetBaseAddress(a), IOSurfaceGetBaseAddress(b),
	    IOSurfaceGetBytesPerRow(a) * IOSurfaceGetHeight(a));
	first = IOSurfaceUnlock(a, kIOSurfaceLockReadOnly, NULL);
	second = IOSurfaceUnlock(b, kIOSurfaceLockReadOnly, NULL);
	if (first != kIOReturnSuccess || second != kIOReturnSuccess)
		return -1;
	return equal;
}

kern_return_t
mak4_status_send_pixels(mach_port_t host, uint64_t identity,
    IOSurfaceRef surface, mach_port_t control)
{
	struct Mak4StatusPixels message;
	mach_port_t port;
	kern_return_t result;

	if (control != MACH_PORT_NULL && !MACH_PORT_VALID(control))
		return KERN_INVALID_RIGHT;
	memset(&message, 0, sizeof(message));
	port = IOSurfaceCreateMachPort(surface);
	if (!MACH_PORT_VALID(port))
		return KERN_RESOURCE_SHORTAGE;
	message.header.msgh_bits = MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND,
	    control != MACH_PORT_NULL ? MACH_MSG_TYPE_MAKE_SEND : 0) |
	    MACH_MSGH_BITS_COMPLEX;
	message.header.msgh_remote_port = host;
	message.header.msgh_local_port = control;
	message.header.msgh_size = sizeof(message);
	message.header.msgh_id = MAK4_STATUS_PIXELS;
	message.body.msgh_descriptor_count = 1;
	message.surface.name = port;
	message.surface.type = MACH_MSG_PORT_DESCRIPTOR;
	message.surface.disposition = MACH_MSG_TYPE_COPY_SEND;
	message.identity = identity;
	result = mach_msg(&message.header, MACH_SEND_MSG | MACH_SEND_TIMEOUT,
	    sizeof(message), 0, MACH_PORT_NULL, 0, MACH_PORT_NULL);
	if (result != MACH_MSG_SUCCESS) {
		/* Pseudo-receive leaves the made reply in the local field. */
		if (MACH_MSGH_BITS_LOCAL(message.header.msgh_bits) ==
		    MACH_MSG_TYPE_PORT_SEND &&
		    MACH_PORT_VALID(message.header.msgh_local_port))
			mach_port_deallocate(mach_task_self(),
			    message.header.msgh_local_port);
		message.header.msgh_local_port = MACH_PORT_NULL;
		mach_msg_destroy(&message.header);
	}
	mach_port_deallocate(mach_task_self(), port);
	return result;
}

static kern_return_t
publish(const char *service, mach_port_t *host, mach_port_t control,
    uint64_t identity, IOSurfaceRef candidate, IOSurfaceRef *current,
    int *published)
{
	kern_return_t result;
	mach_port_type_t type;

	*published = 0;
	if (!candidate)
		return KERN_INVALID_ARGUMENT;
	/* Direct endpoints must remain live even for an unchanged frame. */
	if (!service) {
		result = mach_port_type(mach_task_self(), *host, &type);
		if (result != KERN_SUCCESS || !(type & MACH_PORT_TYPE_SEND))
			return MACH_SEND_INVALID_DEST;
		if (control != MACH_PORT_NULL) {
			result = mach_port_type(mach_task_self(), control,
			    &type);
			if (result != KERN_SUCCESS ||
			    !(type & MACH_PORT_TYPE_RECEIVE))
				return KERN_INVALID_RIGHT;
		}
	}
	/* mak4_status_canvas_finish returns the current frame for equal
	 * pixels, so a different surface is a changed frame. */
	if (candidate == *current)
		return KERN_SUCCESS;
	if (service && !MACH_PORT_VALID(*host)) {
		result = bootstrap_look_up(bootstrap_port, service, host);
		if (result != KERN_SUCCESS)
			return result;
	}
	result = mak4_status_send_pixels(*host, identity, candidate, control);
	if (result == KERN_SUCCESS) {
		CFRetain(candidate);
		if (*current)
			CFRelease(*current);
		*current = candidate;
		*published = 1;
	} else if (service && result != MACH_SEND_TIMED_OUT) {
		mach_port_deallocate(mach_task_self(), *host);
		*host = MACH_PORT_NULL;
	}
	return result;
}

kern_return_t
mak4_status_publish_pixels_to(mach_port_t host, mach_port_t control,
    uint64_t identity, IOSurfaceRef candidate, IOSurfaceRef *current,
    int *published)
{
	return publish(NULL, &host, control, identity, candidate, current,
	    published);
}

kern_return_t
mak4_status_publish_pixels(const char *service, mach_port_t *host,
    uint64_t identity, IOSurfaceRef candidate, IOSurfaceRef *current,
    int *published)
{
	return publish(service, host, MACH_PORT_NULL, identity, candidate,
	    current, published);
}

kern_return_t
mak4_status_receive_pixels(mach_port_t port, mach_msg_timeout_t timeout,
    pid_t *owner, uint64_t *identity, IOSurfaceRef *surface,
    mach_port_t *control)
{
	union {
		mach_msg_header_t header;
		unsigned char bytes[sizeof(struct Mak4StatusPixels) +
		    MAX_TRAILER_SIZE];
	} message;
	struct Mak4StatusPixels *frame;
	mach_msg_audit_trailer_t *audit;
	kern_return_t result;

	*surface = NULL;
	*owner = 0;
	*identity = 0;
	if (control)
		*control = MACH_PORT_NULL;
	result = mach_msg(&message.header, MACH_RCV_MSG | MACH_RCV_TIMEOUT |
	    MACH_RCV_TRAILER_TYPE(MACH_MSG_TRAILER_FORMAT_0) |
	    MACH_RCV_TRAILER_ELEMENTS(MACH_RCV_TRAILER_AUDIT), 0,
	    sizeof(message), port, timeout, MACH_PORT_NULL);
	if (result != MACH_MSG_SUCCESS)
		return result;
	frame = (struct Mak4StatusPixels *)&message;
	result = KERN_INVALID_ARGUMENT;
	if (message.header.msgh_id != MAK4_STATUS_PIXELS ||
	    message.header.msgh_size != sizeof(*frame) ||
	    !(message.header.msgh_bits & MACH_MSGH_BITS_COMPLEX) ||
	    frame->body.msgh_descriptor_count != 1 ||
	    frame->surface.type != MACH_MSG_PORT_DESCRIPTOR ||
	    frame->surface.disposition != MACH_MSG_TYPE_PORT_SEND)
		goto done;
	if (message.header.msgh_remote_port != MACH_PORT_NULL &&
	    (!MACH_PORT_VALID(message.header.msgh_remote_port) ||
	    MACH_MSGH_BITS_REMOTE(message.header.msgh_bits) !=
	    MACH_MSG_TYPE_PORT_SEND))
		goto done;
	audit = (mach_msg_audit_trailer_t *)(message.bytes +
	    round_msg(message.header.msgh_size));
	if (audit->msgh_trailer_type != MACH_MSG_TRAILER_FORMAT_0 ||
	    audit->msgh_trailer_size < sizeof(*audit) ||
	    audit_token_to_euid(audit->msgh_audit) != geteuid())
		goto done;
	*surface = IOSurfaceLookupFromMachPort(frame->surface.name);
	if (!*surface)
		goto done;
	if (IOSurfaceGetPixelFormat(*surface) != 0x42475241) {
		CFRelease(*surface);
		*surface = NULL;
		goto done;
	}
	*owner = audit_token_to_pid(audit->msgh_audit);
	*identity = frame->identity;
	if (control) {
		*control = message.header.msgh_remote_port;
		message.header.msgh_remote_port = MACH_PORT_NULL;
	}
	result = KERN_SUCCESS;
done:
	mach_msg_destroy(&message.header);
	return result;
}

static kern_return_t
lookup(const char *service)
{
	mach_port_t port = MACH_PORT_NULL;
	kern_return_t result;

	result = bootstrap_look_up(bootstrap_port, service, &port);
	if (result == KERN_SUCCESS)
		mach_port_deallocate(mach_task_self(), port);
	return result;
}

int
mak4_status_pixels_denied(const char *service)
{
	return lookup(service) == BOOTSTRAP_NOT_PRIVILEGED;
}

int
mak4_status_pixels_available(const char *service)
{
	return lookup(service) == KERN_SUCCESS;
}

kern_return_t
mak4_status_pixels_listen(const char *name, mach_port_t *port)
{
	name_t service;
	kern_return_t result;

	*port = MACH_PORT_NULL;
	if (strlen(name) >= sizeof(service))
		return KERN_INVALID_ARGUMENT;
	memcpy(service, name, strlen(name) + 1);
	result = mach_port_allocate(mach_task_self(), MACH_PORT_RIGHT_RECEIVE,
	    port);
	if (result != KERN_SUCCESS)
		return result;
	result = mach_port_insert_right(mach_task_self(), *port, *port,
	    MACH_MSG_TYPE_MAKE_SEND);
	if (result == KERN_SUCCESS) {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
		result = bootstrap_register(bootstrap_port, service, *port);
#pragma clang diagnostic pop
	}
	if (result != KERN_SUCCESS) {
		mach_port_mod_refs(mach_task_self(), *port,
		    MACH_PORT_RIGHT_RECEIVE, -1);
		mach_port_deallocate(mach_task_self(), *port);
		*port = MACH_PORT_NULL;
	}
	return result;
}

kern_return_t
mak4_status_pixels_close(mach_port_t port)
{
	kern_return_t result;

	result = mach_port_mod_refs(mach_task_self(), port,
	    MACH_PORT_RIGHT_RECEIVE, -1);
	if (result != KERN_SUCCESS)
		return result;
	return mach_port_deallocate(mach_task_self(), port);
}

/*
 * One byte per alpha and component, built on first use: the shader's pow is
 * a table read per component instead of a pow per component per pixel.
 */
static uint8_t active[256][256];
static int activebuilt;

static void
buildactive(void)
{
	double exponent, v;
	int a, c;

	for (a = 1; a < 256; a++) {
		exponent = 1 / (2 * fmax(0.25, 0.7 * a / 255.0) + 0.5);
		for (c = 0; c < 256; c++) {
			v = pow(c / 255.0, exponent);
			active[a][c] = (uint8_t)lround(fmin(1, v) * 255);
		}
	}
	activebuilt = 1;
}

void
mak4_status_pixels_highlight(unsigned char *pixels, size_t stride,
    size_t width, size_t height)
{
	unsigned char *p, *end;
	const uint8_t *row;
	size_t y;

	if (!activebuilt)
		buildactive();
	for (y = 0; y < height; y++) {
		p = pixels + y * stride;
		for (end = p + width * 4; p < end; p += 4) {
			if (!p[3])
				continue;
			row = active[p[3]];
			p[0] = row[p[0]];
			p[1] = row[p[1]];
			p[2] = row[p[2]];
		}
	}
}
