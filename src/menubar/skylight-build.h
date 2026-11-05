#ifndef MAK4_SKYLIGHT_BUILD_H
#define MAK4_SKYLIGHT_BUILD_H

/* Requires dlfcn.h, mach-o/loader.h, stdint.h and string.h. */
static inline int
mak4_skylight_build(const void *symbol)
{
	const uint8_t uuid[] = {0x99, 0x5b, 0xcb, 0xdd, 0x56, 0x56,
	    0x3d, 0x16, 0xbf, 0xa1, 0x0a, 0xb3, 0x57, 0xc2, 0xa1, 0x3e};
	const struct mach_header_64 *header;
	const struct load_command *command;
	const char *end;
	Dl_info image;
	uint32_t i;

	if (!symbol || !dladdr(symbol, &image))
		return 0;
	header = (const struct mach_header_64 *)image.dli_fbase;
	if (!header || header->magic != MH_MAGIC_64)
		return 0;
	command = (const struct load_command *)(header + 1);
	end = (const char *)command + header->sizeofcmds;
	for (i = 0; i < header->ncmds; i++) {
		if ((const char *)(command + 1) > end ||
		    command->cmdsize < sizeof(*command) ||
		    command->cmdsize > (size_t)(end - (const char *)command))
			return 0;
		if (command->cmd == LC_UUID &&
		    command->cmdsize >= sizeof(struct uuid_command))
			return !memcmp(
			    ((const struct uuid_command *)command)->uuid,
			    uuid, sizeof(uuid));
		command = (const struct load_command *)((const char *)command +
		    command->cmdsize);
	}
	return 0;
}
#endif
