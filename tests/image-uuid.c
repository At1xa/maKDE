#include <mach-o/loader.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/menubar/image-uuid.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: failed %s\n", __FILE__, __LINE__, #x); \
    exit(1); \
} } while (0)

int
main(void)
{
	struct {
		struct mach_header_64 header;
		struct uuid_command uuid, duplicate;
	} image = {0};
	uint8_t expected[16] = {1, 2, 3};
	size_t size = sizeof(image.header) + sizeof(image.uuid), i;

	image.header.magic = MH_MAGIC_64;
	image.header.ncmds = 1;
	image.header.sizeofcmds = sizeof(image.uuid);
	image.uuid.cmd = LC_UUID;
	image.uuid.cmdsize = sizeof(image.uuid);
	memcpy(image.uuid.uuid, expected, sizeof(expected));
	CHECK(mak4_image_uuid(&image, size, expected));
	for (i = 0; i < size; i++)
		CHECK(!mak4_image_uuid(&image, i, expected));
	image.uuid.uuid[15] = 1;
	CHECK(!mak4_image_uuid(&image, size, expected));
	image.uuid.uuid[15] = 0;
	image.uuid.cmdsize = 0;
	CHECK(!mak4_image_uuid(&image, size, expected));
	image.uuid.cmdsize = UINT32_MAX;
	CHECK(!mak4_image_uuid(&image, size, expected));
	image.uuid.cmdsize = sizeof(image.uuid);
	image.header.ncmds = 2;
	CHECK(!mak4_image_uuid(&image, size, expected));
	image.duplicate = image.uuid;
	image.header.sizeofcmds += sizeof(image.duplicate);
	CHECK(!mak4_image_uuid(&image, sizeof(image), expected));
	image.duplicate.cmd = LC_SOURCE_VERSION;
	image.duplicate.cmdsize = 0;
	CHECK(!mak4_image_uuid(&image, sizeof(image), expected));
	image.header.ncmds = 0;
	CHECK(!mak4_image_uuid(&image, sizeof(image), expected));
	CHECK(!mak4_symbol_uuid(NULL, expected));
	puts("PASS: image UUID admission "
	    "and malformed load-command rejection");
	return 0;
}
