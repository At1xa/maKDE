#include <CoreFoundation/CoreFoundation.h>
#include <mach/mach.h>
#include <mach/ndr.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/dock/label-protocol.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); \
    exit(1); \
} } while (0)

int
main(void)
{
	struct mak4_label_request valid = {0}, request;
	unsigned char payload[24] = {0};
	uint32_t magic = 0x61656c61;
	uint64_t length = 3;
	const unsigned char characters[] = {0x41, 0, 0x3d, 0xd8, 0x00, 0xde};
	CFStringRef text;
	unsigned i;

	valid.header.msgh_id = MAK4_PROCESS_LABEL_MESSAGE;
	valid.header.msgh_size = sizeof(valid);
	valid.header.msgh_bits = MACH_MSGH_BITS_COMPLEX;
	valid.body.msgh_descriptor_count = 1;
	valid.data.type = MACH_MSG_OOL_DESCRIPTOR;
	valid.ndr = NDR_record;
	valid.flags = 1;
	CHECK(!mak4_dock_label_decode(&valid, &text) && !text);
	memcpy(payload, &magic, 4);
	memcpy(payload + 8, &length, 8);
	memcpy(payload + 16, characters, sizeof(characters));
	valid.length = valid.data.size = sizeof(payload);
	valid.data.address = payload;
	CHECK(!mak4_dock_label_decode(&valid, &text));
	CHECK(CFEqual(text, CFSTR("A\U0001F600")));
	CFRelease(text);
	for (i = 0; i < 9; i++) {
		request = valid;
		switch (i) {
		case 0: request.header.msgh_size--; break;
		case 1: request.header.msgh_bits = 0; break;
		case 2: request.body.msgh_descriptor_count = 0; break;
		case 3: request.data.type = MACH_MSG_PORT_DESCRIPTOR; break;
		case 4: request.ndr.int_rep ^= 1; break;
		case 5: request.flags = 2; break;
		case 6: request.length--; break;
		case 7: request.length = request.data.size = 15; break;
		case 8: request.data.address = NULL; break;
		}
		text = CFSTR("unchanged");
		CHECK(mak4_dock_label_decode(&request, &text) && !text);
	}
	length = UINT64_MAX;
	memcpy(payload + 8, &length, 8);
	CHECK(mak4_dock_label_decode(&valid, &text) && !text);
	valid.length = valid.data.size = 1024 * 1024 + 1;
	CHECK(mak4_dock_label_decode(&valid, &text) && !text);
	puts("PASS: native label Unicode, clear, envelope "
	    "and length rejection");
	return 0;
}
