/* SkyLight admission and image bounds for code running inside WindowServer. */
#include <dlfcn.h>
#include <mach-o/loader.h>
#include <ptrauth.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "server-skylight.h"
#include "skylight-build.h"

struct skylight_image {
	int resolved;
	int admitted;
	intptr_t slide;
	const uint32_t *text_start;
	size_t text_count;
};

static struct skylight_image image;

static void
resolve_image(void)
{
	void *symbol;
	Dl_info info;
	const struct mach_header_64 *header;
	const uint8_t *cursor;
	uint32_t i, j;

	if (image.resolved)
		return;
	image.resolved = 1;
	symbol = dlsym(RTLD_DEFAULT, "SLSGetDisplayMenubarHeight");
	if (!mak4_skylight_build(symbol) || !dladdr(symbol, &info))
		return;
	header = (const struct mach_header_64 *)info.dli_fbase;
	cursor = (const uint8_t *)(header + 1);
	for (i = 0; i < header->ncmds; i++) {
		const struct load_command *lc =
		    (const struct load_command *)cursor;
		if (lc->cmd == LC_SEGMENT_64) {
			const struct segment_command_64 *seg =
			    (const struct segment_command_64 *)cursor;
			if (!strcmp(seg->segname, "__TEXT")) {
				const struct section_64 *sec =
				    (const struct section_64 *)(seg + 1);
				image.slide = (intptr_t)header -
				    (intptr_t)seg->vmaddr;
				for (j = 0; j < seg->nsects; j++) {
					if (!strcmp(sec[j].sectname,
					    "__text")) {
						image.text_start =
						    (const uint32_t *)(
						    sec[j].addr + image.slide);
						image.text_count =
						    (size_t)(sec[j].size / 4);
						image.admitted = 1;
						return;
					}
				}
			}
		}
		cursor += lc->cmdsize;
	}
}

intptr_t
mak4_skylight_slide(void)
{
	resolve_image();
	return image.admitted ? image.slide : 0;
}

int
mak4_skylight_text(const uint32_t **start, size_t *count)
{
	resolve_image();
	if (!image.admitted)
		return 0;
	if (start)
		*start = image.text_start;
	if (count)
		*count = image.text_count;
	return 1;
}

void *
mak4_skylight_sign_fn(const void *code)
{
	if (!code)
		return NULL;
	return ptrauth_sign_unauthenticated((void *)code,
	    ptrauth_key_function_pointer, 0);
}

void *
mak4_skylight_resolve(const struct mak4_skylight_routine *routine,
    const char **error)
{
	intptr_t slide = mak4_skylight_slide();
	const uint32_t *code;

	if (!slide) {
		if (error)
			*error = "SkyLight image is not admitted; "
			    "left to WindowServer";
		return NULL;
	}
	code = (const uint32_t *)(routine->address + slide);
	if (memcmp(code, routine->words, sizeof(routine->words))) {
		if (error)
			*error = "SkyLight routine does not match its "
			    "recovered instructions";
		return NULL;
	}
	return mak4_skylight_sign_fn(code);
}
