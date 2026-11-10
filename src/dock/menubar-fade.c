#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <mach-o/getsect.h>
#include <mach/mach.h>
#include <ptrauth.h>
#include <stdint.h>
#include <stdio.h>

#include "../inject/calls.h"
#include "import-page.h"
#include "menubar-fade.h"
#include "overview-blur.h"

typedef void (*set_override_fn)(void *transaction, uint64_t space, float alpha);
typedef void (*clear_overrides_fn)(void *transaction);

struct slot {
	void **address;
	void *saved;
};

static struct slot set_slot, clear_slot;
static set_override_fn original_set;
static clear_overrides_fn original_clear;
static unsigned long fades, clears;
static char install_error[128];

static void
wrapped_set(void *transaction, uint64_t space, float alpha)
{
	dispatch_group_enter(mak4_calls());
	original_set(transaction, space, alpha);
	fades++;
	mak4_overview_blur_set_active(alpha < 0.99f);
	dispatch_group_leave(mak4_calls());
}

static void
wrapped_clear(void *transaction)
{
	dispatch_group_enter(mak4_calls());
	original_clear(transaction);
	clears++;
	mak4_overview_blur_set_active(0);
	dispatch_group_leave(mak4_calls());
}

static void **
find_slot(void *target)
{
	const struct mach_header_64 *header =
	    (const struct mach_header_64 *)_dyld_get_image_header(0);
	unsigned long size = 0, i;
	void **section = (void **)getsectiondata(header, "__DATA_CONST",
	    "__auth_got", &size);
	void *wanted;

	if (!section)
		return NULL;
	wanted = ptrauth_strip(target, ptrauth_key_asia);
	for (i = 0; i < size / sizeof(void *); i++)
		if (ptrauth_strip(section[i], ptrauth_key_asia) == wanted)
			return &section[i];
	return NULL;
}

static int
write_slot(void **slot, void *value)
{
	kern_return_t result = import_page_write(slot, value);

	if (result != KERN_SUCCESS) {
		snprintf(install_error, sizeof(install_error),
		    "Cannot write Dock import page: %d", (int)result);
		return 0;
	}
	return 1;
}

static int
replace_slot(struct slot *s, void *target, void *replacement)
{
	void *signed_value;

	s->address = find_slot(target);
	if (!s->address) {
		snprintf(install_error, sizeof(install_error),
		    "Cannot find Dock import slot");
		return 0;
	}
	s->saved = *s->address;
	signed_value = ptrauth_sign_unauthenticated(
	    ptrauth_strip(replacement, ptrauth_key_asia),
	    ptrauth_key_asia, s->address);
	if (!write_slot(s->address, signed_value)) {
		s->address = NULL;
		s->saved = NULL;
		return 0;
	}
	return 1;
}

int
mak4_menubar_fade_active(void)
{
	return set_slot.address != NULL && clear_slot.address != NULL;
}

int
mak4_menubar_fade_install(void)
{
	void *set, *clear;

	if (mak4_menubar_fade_active())
		return 1;
	install_error[0] = '\0';
	set = dlsym(RTLD_DEFAULT, "SLSTransactionSetMenuBarSystemOverrideAlpha");
	clear = dlsym(RTLD_DEFAULT, "SLSTransactionClearMenuBarSystemOverrideAlphas");
	if (!set || !clear) {
		snprintf(install_error, sizeof(install_error),
		    "Missing SkyLight menu-bar override symbols");
		return 0;
	}
	original_set = (set_override_fn)set;
	original_clear = (clear_overrides_fn)clear;
	if (!replace_slot(&set_slot, set, (void *)wrapped_set))
		return 0;
	if (!replace_slot(&clear_slot, clear, (void *)wrapped_clear)) {
		write_slot(set_slot.address, set_slot.saved);
		set_slot.address = NULL;
		set_slot.saved = NULL;
		return 0;
	}
	return 1;
}

void
mak4_menubar_fade_restore(void)
{
	if (set_slot.address)
		write_slot(set_slot.address, set_slot.saved);
	if (clear_slot.address)
		write_slot(clear_slot.address, clear_slot.saved);
	set_slot.address = NULL;
	set_slot.saved = NULL;
	clear_slot.address = NULL;
	clear_slot.saved = NULL;
	fades = clears = 0;
}

const char *
mak4_menubar_fade_error(void)
{
	return install_error;
}

void
mak4_menubar_fade_stats(struct mak4_menubar_fade_stats *out)
{
	out->active = mak4_menubar_fade_active();
	out->fades = fades;
	out->clears = clears;
}
