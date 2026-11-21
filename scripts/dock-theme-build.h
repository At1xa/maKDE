/* Requires mach-o/dyld.h, mach-o/loader.h and string.h. */
static int
dock_theme_build(void)
{
	static const unsigned char uuid[16] = {
		0xc5, 0x39, 0x75, 0xb1, 0x29, 0x56, 0x3e, 0xd4,
		0xb6, 0x99, 0xd4, 0xce, 0x2e, 0x6a, 0x60, 0x2c
	};
	const struct mach_header_64 *image;
	const struct load_command *command;
	unsigned int i;

	image = (const struct mach_header_64 *)_dyld_get_image_header(0);
	if (!image || image->magic != MH_MAGIC_64)
		return 0;
	command = (const struct load_command *)(image + 1);
	for (i = 0; i < image->ncmds; i++) {
		if (command->cmd == LC_UUID)
			return !memcmp(((const struct uuid_command *)command)->uuid,
			    uuid, sizeof(uuid));
		command = (const struct load_command *)((const char *)command +
		    command->cmdsize);
	}
	return 0;
}
