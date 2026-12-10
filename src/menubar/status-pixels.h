/* Requires CoreGraphics, IOSurfaceRef, stdint.h, sys/types.h; mach/mach.h for
 * Mach transport declarations. */
size_t mak4_status_pixels_row(size_t, size_t);
IOSurfaceRef mak4_status_pixels_create(size_t, size_t) CF_RETURNS_RETAINED;
int mak4_status_pixels_available(const char *);
void mak4_status_pixels_highlight(unsigned char *, size_t, size_t, size_t);
#ifdef MACH_PORT_NULL
kern_return_t mak4_status_send_pixels(mach_port_t, uint64_t, IOSurfaceRef,
                                      mach_port_t);
kern_return_t mak4_status_publish_pixels_to(mach_port_t, mach_port_t, uint64_t,
                                            IOSurfaceRef, IOSurfaceRef *,
                                            int *);
kern_return_t mak4_status_publish_pixels(const char *, mach_port_t *, uint64_t,
                                         IOSurfaceRef, IOSurfaceRef *, int *);
kern_return_t mak4_status_pixels_listen(const char *, mach_port_t *);
kern_return_t mak4_status_pixels_close(mach_port_t);
#endif
#ifdef MACH_MSG_SUCCESS
enum {
	MAK4_STATUS_PIXELS = 0x4d345350
};
#pragma pack(push, 4)
struct Mak4StatusPixels {
	mach_msg_header_t header;
	mach_msg_body_t body;
	mach_msg_port_descriptor_t surface;
	uint64_t identity;
};
#pragma pack(pop)
kern_return_t mak4_status_receive_pixels(mach_port_t, mach_msg_timeout_t,
                                         pid_t *, uint64_t *, IOSurfaceRef *,
                                         mach_port_t *);
#endif
