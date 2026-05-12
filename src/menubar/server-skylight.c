/* SkyLight admission for code running inside WindowServer. */
#include <dlfcn.h>
#include <ptrauth.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "image-uuid.h"
#include "server-skylight.h"

/* SLSGetDisplayMenubarHeight in SkyLight 995bcbdd56563d16bfa10ab357c2a13e. */
static const uint64_t skylight_anchor = 0x185eac5bc;
static const uint8_t skylight_uuid[16] = {
	0x99, 0x5b, 0xcb, 0xdd, 0x56, 0x56, 0x3d, 0x16,
	0xbf, 0xa1, 0x0a, 0xb3, 0x57, 0xc2, 0xa1, 0x3e
};

intptr_t
mak4_skylight_slide(void)
{
	static int resolved;
	static intptr_t value;
	void *symbol;

	if (!resolved) {
		symbol = dlsym(RTLD_DEFAULT, "SLSGetDisplayMenubarHeight");
		if (symbol && mak4_symbol_uuid(symbol, skylight_uuid))
			value = (intptr_t)ptrauth_strip(symbol,
			    ptrauth_key_function_pointer) -
			    (intptr_t)skylight_anchor;
		resolved = 1;
	}
	return value;
}

void *
mak4_skylight_resolve(const struct mak4_skylight_routine *routine,
    const char **error)
{
	intptr_t slide = mak4_skylight_slide();
	const uint32_t *code;

	if (!slide) {
		if (error)
			*error = "SkyLight is not the reverse-engineered "
			    "build; left to WindowServer";
		return NULL;
	}
	code = (const uint32_t *)(routine->address + slide);
	if (memcmp(code, routine->words, sizeof(routine->words))) {
		if (error)
			*error = "SkyLight routine does not match its "
			    "recovered instructions";
		return NULL;
	}
	return ptrauth_sign_unauthenticated((void *)code,
	    ptrauth_key_function_pointer, 0);
}
