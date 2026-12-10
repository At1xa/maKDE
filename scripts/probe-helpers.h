/* Requires <mach-o/dyld.h>, <mach-o/loader.h>, <stddef.h>, <stdint.h>,
 * <string.h>. */

static inline int
probe_dyld_mapped(const char *path)
{
	uint32_t i, n = _dyld_image_count();

	for (i = 0; i < n; i++)
		if (!strcmp(_dyld_get_image_name(i), path))
			return 1;
	return 0;
}

static inline int
probe_image_uuid(const void *base, unsigned char out[16])
{
	const struct mach_header_64 *h = base;
	const unsigned char *at, *end;
	uint32_t i;

	if (!h || h->magic != MH_MAGIC_64)
		return 0;
	at = (const unsigned char *)(h + 1);
	end = at + h->sizeofcmds;
	for (i = 0; i < h->ncmds; i++) {
		const struct load_command *lc =
			(const struct load_command *)at;

		if ((size_t)(end - at) < sizeof(*lc) ||
		    lc->cmdsize < sizeof(*lc) ||
		    lc->cmdsize > (size_t)(end - at))
			return 0;
		if (lc->cmd == LC_UUID &&
		    lc->cmdsize >= sizeof(struct uuid_command)) {
			memcpy(out, ((const struct uuid_command *)lc)->uuid,
			       16);
			return 1;
		}
		at += lc->cmdsize;
	}
	return 0;
}
