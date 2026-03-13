#include <dlfcn.h>
#include <mach-o/loader.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "image-uuid.h"

int
mak4_image_uuid(const void *image, size_t size, const uint8_t expected[16])
{
	struct mach_header_64 header;
	struct load_command command;
	struct uuid_command uuid;
	const unsigned char *cursor = image;
	size_t remaining;
	uint32_t i;
	int found = 0;

	if (!image || !expected || size < sizeof(header))
		return 0;
	memcpy(&header, cursor, sizeof(header));
	if (header.magic != MH_MAGIC_64 ||
	    header.sizeofcmds > size - sizeof(header))
		return 0;
	cursor += sizeof(header);
	remaining = header.sizeofcmds;
	for (i = 0; i < header.ncmds; i++) {
		if (remaining < sizeof(command))
			return 0;
		memcpy(&command, cursor, sizeof(command));
		if (command.cmdsize < sizeof(command) ||
		    command.cmdsize > remaining || command.cmdsize % 8)
			return 0;
		if (command.cmd == LC_UUID) {
			if (found || command.cmdsize != sizeof(uuid))
				return 0;
			memcpy(&uuid, cursor, sizeof(uuid));
			if (memcmp(uuid.uuid, expected, sizeof(uuid.uuid)))
				return 0;
			found = 1;
		}
		cursor += command.cmdsize;
		remaining -= command.cmdsize;
	}
	return found && !remaining;
}

int
mak4_symbol_uuid(const void *symbol, const uint8_t expected[16])
{
	Dl_info info;
	const struct mach_header_64 *header;

	if (!symbol || !dladdr(symbol, &info) || !info.dli_fbase)
		return 0;
	header = info.dli_fbase;
	return mak4_image_uuid(header, sizeof(*header) +
	    (size_t)header->sizeofcmds, expected);
}
