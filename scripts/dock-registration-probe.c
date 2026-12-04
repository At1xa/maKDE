/*
 * Registers this probe's PSN and callback only. No UI, application injection,
 * native receive rights or other applications' registrations are touched.
 */
#include <ApplicationServices/ApplicationServices.h>
#include <mach/mach.h>
#include <servers/bootstrap.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../src/dock/registration-protocol.h"

static OSStatus
current_psn(ProcessSerialNumber *psn)
{
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
	return GetCurrentProcess(psn);
#pragma clang diagnostic pop
}

int
main(void)
{
	ProcessSerialNumber psn = { 0, 0 };
	mach_port_t dock = 0, callback = 0;
	uint64_t serial;
	struct mak4_dock_client_registration request = { 0 };
	kern_return_t sent, received;
	_Alignas(8) unsigned char bytes[1024] = { 0 };
	mach_msg_header_t *header = (mach_msg_header_t *)bytes;
	struct mak4_dock_client_geometry geometry = { 0 };
	int valid;
	_Static_assert(sizeof(serial) == sizeof(psn), "opaque PSN");

	if (current_psn(&psn))
		return 1;
	if (bootstrap_look_up(bootstrap_port, "com.apple.dock.server", &dock))
		return 2;
	if (mach_port_allocate(mach_task_self(), MACH_PORT_RIGHT_RECEIVE,
	                       &callback))
		return 3;
	if (mach_port_insert_right(mach_task_self(), callback, callback,
	                           MACH_MSG_TYPE_MAKE_SEND))
		return 4;
	memcpy(&serial, &psn, sizeof(serial));
	mak4_dock_client_registration_init(&request, dock, callback, serial);
	sent = mach_msg(&request.header, MACH_SEND_MSG | MACH_SEND_TIMEOUT,
	                sizeof(request), 0, 0, 2000, 0);
	printf("requestSize=%zu psn=%u:%u sent=%x\n", sizeof(request),
	       psn.highLongOfPSN, psn.lowLongOfPSN, sent);
	received = sent ? sent :
	                  mach_msg(header, MACH_RCV_MSG | MACH_RCV_TIMEOUT, 0,
	                           sizeof(bytes), callback, 3000, 0);
	valid = received == MACH_MSG_SUCCESS &&
	        mak4_dock_client_geometry_decode(header, sizeof(bytes),
	                                         &geometry) != 0;
	if (valid)
		printf("PASS: native initial callback id=%x size=%u "
		       "rect=%g,%g,%g,%g reason=%d orientation=%d "
		       "reserved=%d\n",
		       header->msgh_id, header->msgh_size, geometry.x,
		       geometry.y, geometry.width, geometry.height,
		       geometry.reason, geometry.orientation,
		       geometry.reserved);
	else
		fprintf(stderr,
		        "FAIL: native registration callback result=%x id=%x "
		        "size=%u\n",
		        received, header->msgh_id, header->msgh_size);
	if (received == MACH_MSG_SUCCESS)
		mach_msg_destroy(header);
	mach_port_deallocate(mach_task_self(), callback);
	mach_port_mod_refs(mach_task_self(), callback, MACH_PORT_RIGHT_RECEIVE,
	                   -1);
	mach_port_deallocate(mach_task_self(), dock);
	return valid ? 0 : 1;
}
