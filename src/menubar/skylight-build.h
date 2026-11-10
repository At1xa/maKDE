#ifndef MAK4_SKYLIGHT_BUILD_H
#define MAK4_SKYLIGHT_BUILD_H

/* Requires dlfcn.h, mach-o/loader.h and string.h. */
static inline int
mak4_skylight_build(const void *symbol)
{
	const char path[] = "/System/Library/PrivateFrameworks/SkyLight.framework";
	const struct mach_header_64 *header;
	const char *name;
	Dl_info image;

	if (!symbol || !dladdr(symbol, &image) || !image.dli_fname)
		return 0;
	header = (const struct mach_header_64 *)image.dli_fbase;
	if (!header || header->magic != MH_MAGIC_64)
		return 0;
	if (strncmp(image.dli_fname, path, sizeof(path) - 1))
		return 0;
	name = image.dli_fname + sizeof(path) - 1;
	return !strcmp(name, "/SkyLight") ||
	    !strcmp(name, "/Versions/A/SkyLight");
}
#endif
