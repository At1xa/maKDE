#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "../src/dock/registration-protocol.h"

int
main(void)
{
	struct mak4_dock_client_registration reg;
	struct mak4_dock_client_geometry geom, decoded;

	assert(sizeof(struct mak4_dock_client_registration) == 56);
	assert(offsetof(struct mak4_dock_client_registration, processSerial) == 48);
	assert(sizeof(struct mak4_dock_client_geometry) == 76);
	assert(offsetof(struct mak4_dock_client_geometry, reason) == 64);

	mak4_dock_client_registration_init(&reg, 11, 22, 0x12345678ULL);
	assert(reg.header.msgh_remote_port == 11);
	assert(reg.callback.name == 22);
	assert(reg.callback.disposition == MACH_MSG_TYPE_COPY_SEND);
	assert(reg.processSerial == 0x12345678ULL);
	assert(!mak4_dock_client_registration_valid(&reg));

	reg.callback.disposition = MACH_MSG_TYPE_PORT_SEND;
	assert(mak4_dock_client_registration_valid(&reg));
	reg.callback.name = MACH_PORT_NULL;
	assert(!mak4_dock_client_registration_valid(&reg));

	memset(&geom, 0, sizeof(geom));
	geom.header.msgh_size = sizeof(geom);
	geom.header.msgh_id = MAK4_DOCK_CLIENT_GEOMETRY_MSG;
	geom.ndr = NDR_record;
	geom.x = 1.0;
	geom.y = 2.0;
	geom.width = 1440.0;
	geom.height = 48.0;
	geom.reason = 3;
	geom.orientation = 1;

	assert(mak4_dock_client_geometry_decode(&geom.header, sizeof(geom), &decoded));
	assert(decoded.width == 1440.0 && decoded.height == 48.0 && decoded.reason == 3);
	assert(!mak4_dock_client_geometry_decode(&geom.header, sizeof(geom) - 1, &decoded));
	geom.header.msgh_bits |= MACH_MSGH_BITS_COMPLEX;
	assert(!mak4_dock_client_geometry_decode(&geom.header, sizeof(geom), &decoded));

	puts("PASS: native Dock registration and geometry message layouts and validation");
	return 0;
}
