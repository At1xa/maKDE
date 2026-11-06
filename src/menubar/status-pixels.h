#ifndef MAK4_STATUS_PIXELS_H
#define MAK4_STATUS_PIXELS_H

#include <CoreGraphics/CoreGraphics.h>
#include <IOSurface/IOSurfaceRef.h>
#include <mach/mach.h>
#include <stdint.h>
#include <sys/types.h>

enum { MAK4_STATUS_PIXELS = 0x4d345350 };

#pragma pack(push, 4)
struct Mak4StatusPixels {
	mach_msg_header_t header;
	mach_msg_body_t body;
	mach_msg_port_descriptor_t surface;
	uint64_t identity;
};
#pragma pack(pop)

#ifdef __cplusplus
extern "C" {
#endif
size_t mak4_status_pixels_row(size_t width, size_t height);
IOSurfaceRef mak4_status_pixels_create(size_t width, size_t height)
    CF_RETURNS_RETAINED;
/* Clears the surface and returns an owned context while locked. */
CGContextRef mak4_status_pixels_lock(IOSurfaceRef surface) CF_RETURNS_RETAINED;
int mak4_status_pixels_unlock(IOSurfaceRef surface,
    CGContextRef CF_CONSUMED context);
/* One for equal, zero for different, minus one for a lock failure. */
int mak4_status_pixels_equal(IOSurfaceRef a, IOSurfaceRef b);
/* control is an optional receive right; the receiver gets a send right. */
kern_return_t mak4_status_send_pixels(mach_port_t host, uint64_t identity,
    IOSurfaceRef surface, mach_port_t control);
/* Direct capabilities require no service lookup; current belongs to this session. */
kern_return_t mak4_status_publish_pixels_to(mach_port_t host,
    mach_port_t control, uint64_t identity, IOSurfaceRef candidate,
    IOSurfaceRef *current, int *published);
/* Retains sent frames in current. CANDIDATE comes from mak4_status_canvas_finish
 * against CURRENT, which returns CURRENT for identical pixels; published is zero
 * for that unchanged frame. */
kern_return_t mak4_status_publish_pixels(const char *service,
    mach_port_t *host, uint64_t identity, IOSurfaceRef candidate,
    IOSurfaceRef *current, int *published);
/*
 * On success, the caller owns surface and control's optional send right.
 * Passing NULL for control releases that right without retaining it.
 */
kern_return_t mak4_status_receive_pixels(mach_port_t port,
    mach_msg_timeout_t timeout, pid_t *owner, uint64_t *identity,
    IOSurfaceRef *surface, mach_port_t *control);
/*
 * Nonzero when the sandbox refuses this process the service. An absent
 * service is not a refusal: the host may not be running yet.
 */
int mak4_status_pixels_denied(const char *service);
/* A receiver exists now and this process can look it up. */
int mak4_status_pixels_available(const char *service);
kern_return_t mak4_status_pixels_listen(const char *name, mach_port_t *port);
kern_return_t mak4_status_pixels_close(mach_port_t port);
/*
 * Kirigami's Icon.active (icon.frag, highlight_amount 0.7) in place on
 * premultiplied pixels whose alpha is the fourth byte.
 */
void mak4_status_pixels_highlight(unsigned char *pixels, size_t stride,
    size_t width, size_t height);
#ifdef __cplusplus
}
#endif
#endif
