#include <CoreFoundation/CoreFoundation.h>
#include <mach/mach.h>
#include <mach/ndr.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "label-protocol.h"

/* HIServices d0411616d58f31329ee0d4234e59c6bf, _DSSetProcessLabel. */
typedef char LabelLayout[
    sizeof(struct mak4_label_request) == 116 &&
    offsetof(struct mak4_label_request, data) == 28 &&
    offsetof(struct mak4_label_request, processSerial) == 52 &&
    offsetof(struct mak4_label_request, flags) == 112 ? 1 : -1];

const char *
mak4_dock_label_decode(const struct mak4_label_request *r, CFStringRef *text)
{
	const unsigned char *bytes;
	uint32_t magic, kind;
	uint64_t characters;

	*text = NULL;
	if (r->header.msgh_id != MAK4_PROCESS_LABEL_MESSAGE ||
	    r->header.msgh_size != sizeof(*r) ||
	    !(r->header.msgh_bits & MACH_MSGH_BITS_COMPLEX))
		return "unsupported label request header";
	if (r->body.msgh_descriptor_count != 1 ||
	    r->data.type != MACH_MSG_OOL_DESCRIPTOR)
		return "unsupported label descriptor";
	if (memcmp(&r->ndr, &NDR_record, sizeof(NDR_record)))
		return "unsupported label byte order";
	if (r->flags != 1)
		return "unsupported label slot";
	if (r->length != r->data.size || r->length > 1024 * 1024)
		return "invalid label byte count";
	if (!r->length)
		return NULL;
	if (!r->data.address || r->length < 16)
		return "truncated label string";
	bytes = r->data.address;
	memcpy(&magic, bytes, 4);
	memcpy(&kind, bytes + 4, 4);
	memcpy(&characters, bytes + 8, 8);
	if (magic != 0x61656c61 || kind)
		return "unsupported AX string encoding";
	if (characters > (r->length - 16) / 2)
		return "truncated label characters";
	*text = CFStringCreateWithBytes(NULL, bytes + 16,
	    (CFIndex)(characters * 2), kCFStringEncodingUTF16LE, false);
	return *text ? NULL : "invalid label text";
}
