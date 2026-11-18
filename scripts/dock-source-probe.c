#include <ApplicationServices/ApplicationServices.h>
#include <CoreFoundation/CoreFoundation.h>
#include <dlfcn.h>
#include <mach/mach.h>
#include <mach/mig.h>
#include <mach/mig_errors.h>
#include <mach-o/loader.h>
#include <mach-o/getsect.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#if __has_feature(ptrauth_calls)
#include <ptrauth.h>
#endif

#include "../src/dock/handoff-protocol.h"

#define CHECK(e) do { \
        if (!(e)) { \
                fprintf(stderr, "%d: %s\n", __LINE__, #e); \
                exit(1); \
        } \
} while (0)

typedef CFRunLoopSourceRef (*Create)(CFAllocatorRef, CFIndex, const void *,
    uint32_t, mach_port_t, void *);
typedef mach_port_t (*PortOf)(CFRunLoopSourceRef);
static unsigned calls;

static unsigned long
offset(void *symbol, const void *base)
{
#if __has_feature(ptrauth_calls)
	symbol = ptrauth_strip(symbol, ptrauth_key_function_pointer);
#endif
	return (unsigned long)((char *)symbol - (const char *)base);
}

static void
request(mach_msg_header_t *in, mach_msg_header_t *out)
{
	(void)in;

	((mig_reply_error_t *)out)->RetCode = MIG_NO_REPLY;
	calls++;
}

static mig_routine_t
lookup(mach_msg_header_t *in)
{
	return in->msgh_id == 100 ? request : NULL;
}

static mach_port_t
membership(mach_port_t port)
{
	mach_port_t *sets, set;
	size_t count;

	CHECK(mak4_dock_server_sets(port, &sets, &count) == KERN_SUCCESS);
	set = count ? sets[0] : MACH_PORT_NULL;
	free(sets);
	return set;
}

int
main(void)
{
	struct mig_subsystem subsystem = { lookup, 100, 101,
	    sizeof(mig_reply_error_t), 0, {{ .stub_routine = request } } };
	struct {
		mach_msg_header_t header;
		mach_msg_body_t body;
		mach_msg_port_descriptor_t port;
		unsigned char trailer[MAX_TRAILER_SIZE];
	} move;
	Create create = (Create)dlsym(RTLD_DEFAULT,
	    "MSHCreateMIGServerSource");
	PortOf portof = (PortOf)dlsym(RTLD_DEFAULT,
	    "MSHGetMachPortFromSource");
	CFRunLoopSourceRef source;
	mach_port_t port, transfer, *sets;
	size_t nsets, j;
	mach_msg_header_t message;
	Dl_info info;
	FILE *dump;
	unsigned long textsize;
	uint8_t *text;
	int i;
	const char *symbols[] = { "CoreDockSetProcessLabel",
	    "CoreDockSetMinimizeInPlace", "CoreDockSetDashboardInDock",
	    "CoreDockRegisterClientWithRunLoop", NULL };

	CHECK(create && portof && dladdr((void *)create, &info));
	printf("%s create offset 0x%lx\n", info.dli_fname,
	    offset((void *)create, info.dli_fbase));
	for (i = 0; symbols[i]; i++)
		printf("%s offset 0x%lx\n", symbols[i],
		    offset(dlsym(RTLD_DEFAULT, symbols[i]), info.dli_fbase));
	dump = fopen("build/probe/hiservices-source-text.bin", "wb");
	text = getsegmentdata(info.dli_fbase, "__TEXT", &textsize);
	CHECK(dump && text && fwrite(text, 1, textsize, dump) == textsize);
	CHECK(fclose(dump) == 0);
	source = create(NULL, 0, &subsystem, 0, MACH_PORT_NULL, NULL);
	CHECK(source);
	port = portof(source);
	CFRunLoopAddSource(CFRunLoopGetMain(), source, kCFRunLoopCommonModes);
	CFRunLoopAddSource(CFRunLoopGetMain(), source, CFSTR("mak4ProbeMode"));
	CHECK(mak4_dock_server_sets(port, &sets, &nsets) == KERN_SUCCESS);
	CHECK(nsets > 1);
	CHECK(mach_port_insert_right(mach_task_self(), port, port,
	    MACH_MSG_TYPE_MAKE_SEND) == 0);
	CHECK(mach_port_allocate(mach_task_self(), MACH_PORT_RIGHT_RECEIVE,
	    &transfer) == 0);
	for (i = 0; i < 3; i++) {
		memset(&move, 0, sizeof(move));
		move.header.msgh_bits =
		    MACH_MSGH_BITS(MACH_MSG_TYPE_MAKE_SEND, 0) |
		    MACH_MSGH_BITS_COMPLEX;
		move.header.msgh_size = sizeof(move) - sizeof(move.trailer);
		move.header.msgh_remote_port = transfer;
		move.body.msgh_descriptor_count = 1;
		move.port.name = port;
		move.port.disposition = MACH_MSG_TYPE_MOVE_RECEIVE;
		move.port.type = MACH_MSG_PORT_DESCRIPTOR;
		CHECK(mach_msg(&move.header, MACH_SEND_MSG,
		    move.header.msgh_size,
		    0, MACH_PORT_NULL, 0, MACH_PORT_NULL) == 0);
		CHECK(mach_msg(&move.header, MACH_RCV_MSG, 0, sizeof(move),
		    transfer, 0, MACH_PORT_NULL) == 0);
		CHECK(move.port.name == port);
		CHECK(membership(port) == MACH_PORT_NULL);
		for (j = 0; j < nsets; j++)
			CHECK(mach_port_insert_member(mach_task_self(),
			    port, sets[j]) == 0);
		memset(&message, 0, sizeof(message));
		message.msgh_bits = MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND, 0);
		message.msgh_size = sizeof(message);
		message.msgh_remote_port = port;
		message.msgh_id = 100;
		CHECK(mach_msg(&message, MACH_SEND_MSG, sizeof(message), 0,
		    MACH_PORT_NULL, 0, MACH_PORT_NULL) == 0);
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.05, false);
		CHECK(calls == (unsigned)i + 1);
	}
	CFRunLoopSourceInvalidate(source);
	CFRelease(source);
	free(sets);
	mach_port_mod_refs(mach_task_self(), transfer,
	    MACH_PORT_RIGHT_RECEIVE, -1);
	puts("PASS: MSH source receives after three move/return cycles");
	return 0;
}
