#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <mach-o/getsect.h>
#include <mach/mach.h>
#include <ptrauth.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../inject/calls.h"
#include "import-page.h"
#include "menubar-fade.h"
#include "overview-notice.h"

typedef void (*set_override_fn)(void *transaction, uint64_t space, float alpha);
typedef void (*clear_overrides_fn)(void *transaction);
typedef void (*set_system_alpha_fn)(void *transaction, uint32_t window, float alpha);

struct slot {
	void **address;
	void *saved;
};

struct window_entry {
	uint32_t id;
	uint64_t space;
};

static struct slot set_slot, clear_slot;
static set_override_fn original_set;
static clear_overrides_fn original_clear;
static set_system_alpha_fn set_system_alpha;
static struct window_entry windows[256];
static size_t window_count;
static CFMessagePortRef registry;
static unsigned long fades, clears, applied;
static float last_alpha = 1.0f, min_alpha = 1.0f;
static char install_error[128];

static void
register_windows(CFDataRef data)
{
	const char *p, *end;
	char *next;
	unsigned long long id, space;

	window_count = 0;
	if (!data)
		return;
	p = (const char *)CFDataGetBytePtr(data);
	end = p + CFDataGetLength(data);
	while (window_count < 256 && p < end) {
		while (p < end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r'))
			p++;
		if (p >= end)
			break;
		id = strtoull(p, &next, 10);
		if (next == p || next > end)
			break;
		p = next;
		while (p < end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r'))
			p++;
		if (p >= end)
			break;
		space = strtoull(p, &next, 10);
		if (next == p || next > end)
			break;
		p = next;
		if (id && space) {
			windows[window_count].id = (uint32_t)id;
			windows[window_count].space = (uint64_t)space;
			window_count++;
		}
	}
}

static CFDataRef
receive_windows(CFMessagePortRef port, SInt32 msgid, CFDataRef data, void *info)
{
	(void)port;
	(void)msgid;
	(void)info;
	register_windows(data);
	return NULL;
}

static void
release_registry(void)
{
	if (registry) {
		CFMessagePortInvalidate(registry);
		CFRelease(registry);
		registry = NULL;
	}
}

static int
listen_fade(void)
{
	CFRunLoopSourceRef source;

	registry = CFMessagePortCreateLocal(NULL, CFSTR("org.mak4.panel.fade"),
	    receive_windows, NULL, NULL);
	if (!registry) {
		snprintf(install_error, sizeof(install_error),
		    "Panel fade registry is already owned");
		return 0;
	}
	source = CFMessagePortCreateRunLoopSource(NULL, registry, 0);
	CFRunLoopAddSource(CFRunLoopGetMain(), source, kCFRunLoopCommonModes);
	CFRelease(source);
	return 1;
}

static void
collect_windows(void)
{
	CFMessagePortRef host;
	CFDataRef response = NULL;
	SInt32 result;

	window_count = 0;
	host = CFMessagePortCreateRemote(NULL, CFSTR("org.mak4.panel.host"));
	if (!host)
		return;
	result = CFMessagePortSendRequest(host, 3, NULL, 0.01, 0.01,
	    kCFRunLoopDefaultMode, &response);
	CFRelease(host);
	if (result == kCFMessagePortSuccess && response)
		register_windows(response);
	if (response)
		CFRelease(response);
}

static void
wrapped_set(void *transaction, uint64_t space, float alpha)
{
	size_t i;

	dispatch_group_enter(mak4_calls());
	original_set(transaction, space, alpha);
	fades++;
	mak4_overview_notice_set_active(alpha < 0.99f);
	for (i = 0; i < window_count; i++) {
		if (!space || !windows[i].space || windows[i].space == space) {
			set_system_alpha(transaction, windows[i].id, alpha);
			applied++;
			last_alpha = alpha;
			if (alpha < min_alpha)
				min_alpha = alpha;
		}
	}
	dispatch_group_leave(mak4_calls());
}

static void
wrapped_clear(void *transaction)
{
	size_t i;

	dispatch_group_enter(mak4_calls());
	original_clear(transaction);
	clears++;
	mak4_overview_notice_set_active(0);
	for (i = 0; i < window_count; i++)
		set_system_alpha(transaction, windows[i].id, 1.0f);
	if (window_count)
		last_alpha = 1.0f;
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
	set_system_alpha = (set_system_alpha_fn)dlsym(RTLD_DEFAULT,
	    "SLSTransactionSetWindowSystemAlpha");
	if (!set || !clear || !set_system_alpha) {
		snprintf(install_error, sizeof(install_error),
		    "Missing SkyLight menu-bar fade symbols");
		return 0;
	}
	original_set = (set_override_fn)set;
	original_clear = (clear_overrides_fn)clear;
	if (!listen_fade())
		return 0;
	collect_windows();
	if (!replace_slot(&set_slot, set, (void *)wrapped_set)) {
		release_registry();
		return 0;
	}
	if (!replace_slot(&clear_slot, clear, (void *)wrapped_clear)) {
		write_slot(set_slot.address, set_slot.saved);
		set_slot.address = NULL;
		set_slot.saved = NULL;
		release_registry();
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
	window_count = 0;
	release_registry();
	fades = clears = applied = 0;
	last_alpha = min_alpha = 1.0f;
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
	out->applied = applied;
	out->last_alpha = last_alpha;
	out->min_alpha = min_alpha;
	out->windows = window_count;
}
