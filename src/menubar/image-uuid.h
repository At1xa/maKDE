/* Requires stddef.h and stdint.h; objc/runtime.h for AppKit checks. */
#ifdef MH_MAGIC_64
static inline int
mkd_macho_uuid_read(const void *image, size_t size, uint8_t out[16])
{
	struct mach_header_64 header;
	struct load_command command;
	struct uuid_command uuid;
	const unsigned char *cursor = (const unsigned char *)image;
	uint8_t tmp[16];
	size_t remaining;
	uint32_t i;
	int found = 0;

	if (!image || !out || size < sizeof(header))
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
			memcpy(tmp, uuid.uuid, sizeof(tmp));
			found = 1;
		}
		cursor += command.cmdsize;
		remaining -= command.cmdsize;
	}
	if (!found || remaining)
		return 0;
	memcpy(out, tmp, sizeof(tmp));
	return 1;
}
#endif
int mkd_image_uuid(const void *image, size_t size, const uint8_t expected[16]);
int mkd_symbol_uuid(const void *symbol, const uint8_t expected[16]);
int mkd_symbol_in_image(const void *symbol, const char *path_prefix);
int mkd_image_text_for_symbol(const void *symbol, const char *path_prefix,
                              const uint32_t **words, size_t *count);
int mkd_main_image_text(const char *exact_path, const uint32_t **words,
                        size_t *count);
#ifdef _OBJC_RUNTIME_H
int mkd_appkit_implementation(IMP implementation);
Method mkd_appkit_method(Class type, const char *name, const char *encoding,
                          int meta);
#endif
