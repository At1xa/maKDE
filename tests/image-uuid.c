#include <mach-o/loader.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/menubar/arm64-match.h"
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
	CHECK(mkd_image_uuid(&image, size, expected));
	for (i = 0; i < size; i++)
		CHECK(!mkd_image_uuid(&image, i, expected));
	image.uuid.uuid[15] = 1;
	CHECK(!mkd_image_uuid(&image, size, expected));
	image.uuid.uuid[15] = 0;
	image.uuid.cmdsize = 0;
	CHECK(!mkd_image_uuid(&image, size, expected));
	image.uuid.cmdsize = UINT32_MAX;
	CHECK(!mkd_image_uuid(&image, size, expected));
	image.uuid.cmdsize = sizeof(image.uuid);
	image.header.ncmds = 2;
	CHECK(!mkd_image_uuid(&image, size, expected));
	image.duplicate = image.uuid;
	image.header.sizeofcmds += sizeof(image.duplicate);
	CHECK(!mkd_image_uuid(&image, sizeof(image), expected));
	image.duplicate.cmd = LC_SOURCE_VERSION;
	image.duplicate.cmdsize = 0;
	CHECK(!mkd_image_uuid(&image, sizeof(image), expected));
	image.header.ncmds = 0;
	CHECK(!mkd_image_uuid(&image, sizeof(image), expected));
	CHECK(!mkd_symbol_uuid(NULL, expected));
	CHECK(!mkd_symbol_in_image(NULL, "/usr/lib/"));
	CHECK(!mkd_symbol_in_image((const void *)&puts, ""));
	CHECK(mkd_symbol_in_image((const void *)&puts, "/usr/lib/"));
	CHECK(!mkd_symbol_in_image((const void *)&puts,
	                           "/System/Library/Frameworks/"));
	{
		static const uint32_t good_pro[4] = { 0xd503237fu, 0xd104c3ffu,
			                              0x6d0c2bebu, 0xa9027bfdu };
		static const uint32_t bad_adrp[4] = { 0xd503237fu, 0x90000008u,
			                              0xa9014ff4u, 0xa9027bfdu };
		static const uint32_t bad_bl[4] = { 0xd503237fu, 0x94000001u,
			                            0xa9014ff4u, 0xa9027bfdu };
		static const uint32_t bad_cbz[4] = { 0xd503237fu, 0xb4000040u,
			                             0xa9014ff4u, 0xa9027bfdu };
		static const uint32_t adrp_str[2] = { 0x90000008u, 0xf9022d00u };
		static const uint32_t adrp_bad[2] = { 0x90000008u, 0xf9022d20u };
		unsigned rt = 31;
		uintptr_t got;

		CHECK(mkd_arm64_prologue_ok(good_pro, 4));
		CHECK(!mkd_arm64_prologue_ok(good_pro, 0));
		CHECK(!mkd_arm64_prologue_ok(bad_adrp, 4));
		CHECK(!mkd_arm64_prologue_ok(bad_bl, 4));
		CHECK(!mkd_arm64_prologue_ok(bad_cbz, 4));
		got = mkd_arm64_adrp_str64(adrp_str, &rt);
		CHECK(got == (((uintptr_t)adrp_str & ~(uintptr_t)0xfffu) +
		              0x458u) &&
		      rt == 0u);
		CHECK(!mkd_arm64_adrp_str64(adrp_bad, &rt));
	}
	puts("PASS: image UUID admission, image-origin checks, "
	     "and ARM64 structural helpers");
	return 0;
}
