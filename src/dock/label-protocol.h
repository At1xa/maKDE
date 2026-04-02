#ifndef MAK4_DOCK_LABEL_PROTOCOL_H
#define MAK4_DOCK_LABEL_PROTOCOL_H

/* Requires CoreFoundation, mach/mach.h, mach/ndr.h and stdint.h. */
enum { MAK4_PROCESS_LABEL_MESSAGE = 0x17925 };
#pragma pack(push, 4)
struct mak4_label_request {
	mach_msg_header_t header;
	mach_msg_body_t body;
	mach_msg_ool_descriptor_t data;
	NDR_record_t ndr;
	uint64_t processSerial;
	uint32_t length;
	double rectangle[4], size[2];
	uint32_t flags;
};
#pragma pack(pop)

#ifdef __cplusplus
extern "C" {
#endif
/* NULL on success; a clear returns NULL text. Caller releases successful text.
 * Caller authenticates the audit trailer and destroys the Mach message. */
const char *mak4_dock_label_decode(const struct mak4_label_request *request,
    CFStringRef *text);
#ifdef __cplusplus
}
#endif
#endif
