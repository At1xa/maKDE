#include <CoreFoundation/CoreFoundation.h>
#include <libkern/OSByteOrder.h>
#include <mach-o/fat.h>
#include <mach-o/loader.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../src/menubar/notification-owner.h"

#define CHECK(e) do { if (!(e)) { \
	fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #e); \
	return 1; \
} } while (0)

int
main(int argc, char **argv)
{
	struct fixture {
		struct mach_header_64 header;
		struct segment_command_64 segment;
		struct section_64 section[2];
		uint32_t code[17];
		char selector[23];
	} image = {0};
	const uint32_t sequence[] = {
		0x4ea01c0b, 0xaa1303e0, 0x94000001, 0xaa1703e0, 0x94000001,
		0x4ea01c09, 0x1e6b3800, 0x1e6c1001, 0x1e610800,
		0x1e64c000, 0x1e602960, 0x1e761001, 0x1e612921,
		0x1e631002, 0x1e622821, 0x1e612000, 0x1e609c2b
	};
	char path[] = "/tmp/mak4-notification-owner.XXXXXX";
	int fd;

	image.header.magic = MH_MAGIC_64;
	image.header.cputype = CPU_TYPE_ARM64;
	image.header.filetype = MH_EXECUTE;
	image.header.ncmds = 1;
	image.header.sizeofcmds = sizeof(image.segment) + sizeof(image.section);
	image.segment.cmd = LC_SEGMENT_64;
	image.segment.cmdsize = image.header.sizeofcmds;
	image.segment.nsects = 2;
	strcpy(image.section[0].sectname, "__text");
	strcpy(image.section[0].segname, "__TEXT");
	image.section[0].offset = offsetof(struct fixture, code);
	image.section[0].size = sizeof(sequence);
	strcpy(image.section[1].sectname, "__objc_methname");
	strcpy(image.section[1].segname, "__TEXT");
	image.section[1].offset = offsetof(struct fixture, selector);
	image.section[1].size = sizeof(image.selector);
	strcpy(image.selector, "_revealedMenuBarHeight");
	memcpy(image.code, sequence, sizeof(sequence));
	fd = mkstemp(path);
	CHECK(fd >= 0);
	CHECK(write(fd, &image, sizeof(image)) == sizeof(image));
	CHECK(!close(fd));
	CHECK(mak4_notification_owner_image(path));
	CHECK(mak4_notification_owner_image(path));
	CHECK(!mak4_notification_owner_image(argv[0]));
	CHECK(!unlink(path));
	CHECK(!mak4_notification_owner_image(path));
	if (argc == 2)
		CHECK(mak4_notification_owner_image(argv[1]));
	{
		struct fat_fixture {
			struct fat_header fat;
			struct fat_arch arch;
			struct mach_header_64 header;
			struct {
				struct dylib_command cmd;
				char path[80];
			} dylib;
		} fat_image = {0};
		char fat_path[] = "/tmp/mak4-client-owner.XXXXXX";

		fat_image.fat.magic = FAT_CIGAM;
		fat_image.fat.nfat_arch = OSSwapHostToBigInt32(1);
		fat_image.arch.cputype = OSSwapHostToBigInt32(CPU_TYPE_ARM64);
		fat_image.arch.offset = OSSwapHostToBigInt32(
		    (uint32_t)offsetof(struct fat_fixture, header));
		fat_image.arch.size = OSSwapHostToBigInt32(
		    (uint32_t)(sizeof(fat_image.header) +
		    sizeof(fat_image.dylib)));
		fat_image.header.magic = MH_MAGIC_64;
		fat_image.header.cputype = CPU_TYPE_ARM64;
		fat_image.header.filetype = MH_EXECUTE;
		fat_image.header.ncmds = 1;
		fat_image.header.sizeofcmds = sizeof(fat_image.dylib);
		fat_image.dylib.cmd.cmd = LC_LOAD_DYLIB;
		fat_image.dylib.cmd.cmdsize = sizeof(fat_image.dylib);
		fat_image.dylib.cmd.dylib.name.offset =
		    sizeof(fat_image.dylib.cmd);
		strcpy(fat_image.dylib.path,
		    "/System/Library/PrivateFrameworks/MenuBarClient.framework/"
		    "MenuBarClient");
		fd = mkstemp(fat_path);
		CHECK(fd >= 0);
		CHECK(write(fd, &fat_image, sizeof(fat_image)) ==
		    sizeof(fat_image));
		CHECK(!close(fd));
		CHECK(!mak4_notification_owner_image(fat_path));
		CHECK(mak4_status_client_image(fat_path));
		CHECK(!unlink(fat_path));
	}
	puts("PASS: executable padding contract admission and cached image identity");
	return 0;
}
