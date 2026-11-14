#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <mach-o/getsect.h>
#include <mach/mach.h>
#include <notify.h>
#include <os/lock.h>
#include <ptrauth.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../inject/calls.h"
#include "fade-channel.h"
#include "import-page.h"
#include "menubar-fade.h"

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

static os_unfair_lock state_lock = OS_UNFAIR_LOCK_INIT;
static struct slot set_slot, clear_slot;
static set_override_fn original_set;
static clear_overrides_fn original_clear;
static set_system_alpha_fn set_system_alpha;
static mak4_menubar_fade_observer overview_observer;
static struct window_entry windows[256];
static size_t window_count;
static CFMessagePortRef registry;
static int notify_token = -1;
static int status_enabled;
static int overview_active;
static int overview_token = -1;
static unsigned long fades, clears, applied;
static float last_alpha = 1.0f, min_alpha = 1.0f;
static char install_error[128];

static void
write_status_now(void)
{
	struct mak4_menubar_fade_stats stats;
	char line[256];

	if (!status_enabled)
		return;
	mak4_menubar_fade_stats(&stats);
	snprintf(line, sizeof(line),
	    "pid=%d active=%d fades=%lu clears=%lu applied=%lu alpha=%.4f "
	    "minAlpha=%.4f windows=%zu error=%s\n",
	    (int)getpid(), stats.active, stats.fades, stats.clears,
	    stats.applied, stats.last_alpha, stats.min_alpha, stats.windows,
	    install_error);
	mak4_fade_channel_write_status(line);
}

static void
schedule_status_write(void)
{
	if (!status_enabled)
		return;
	dispatch_group_enter(mak4_calls());
	dispatch_async(dispatch_get_main_queue(), ^{
		write_status_now();
		dispatch_group_leave(mak4_calls());
	});
}

static void
register_windows_bytes(const char *p, size_t length)
{
	struct window_entry parsed[256];
	const char *end;
	char *next;
	unsigned long long id, space;
	size_t count = 0;

	if (p && length) {
		end = p + length;
		while (count < 256 && p < end) {
			while (p < end &&
			    (*p == ' ' || *p == '\t' || *p == '\n' ||
			    *p == '\r'))
				p++;
			if (p >= end)
				break;
			id = strtoull(p, &next, 10);
			if (next == p || next > end)
				break;
			p = next;
			while (p < end &&
			    (*p == ' ' || *p == '\t' || *p == '\n' ||
			    *p == '\r'))
				p++;
			if (p >= end)
				break;
			space = strtoull(p, &next, 10);
			if (next == p || next > end)
				break;
			p = next;
			if (id && space) {
				parsed[count].id = (uint32_t)id;
				parsed[count].space = (uint64_t)space;
				count++;
			}
		}
	}
	os_unfair_lock_lock(&state_lock);
	if (count)
		memcpy(windows, parsed, count * sizeof(*parsed));
	window_count = count;
	os_unfair_lock_unlock(&state_lock);
}

static void
register_windows(CFDataRef data)
{
	if (!data) {
		register_windows_bytes(NULL, 0);
		return;
	}
	register_windows_bytes((const char *)CFDataGetBytePtr(data),
	    (size_t)CFDataGetLength(data));
}

static void
read_windows_file(void)
{
	char buf[8192];
	size_t length = 0;

	if (!mak4_fade_channel_read(buf, sizeof(buf), &length))
		return;
	register_windows_bytes(buf, length);
	write_status_now();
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

static void
release_notify(void)
{
	if (notify_token >= 0) {
		notify_cancel(notify_token);
		notify_token = -1;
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

static int
listen_notify(void)
{
	char name[128];

	mak4_fade_channel_name(name, sizeof(name));
	if (notify_register_dispatch(name, &notify_token,
	    dispatch_get_main_queue(), ^(int token) {
		(void)token;
		dispatch_group_enter(mak4_calls());
		read_windows_file();
		dispatch_group_leave(mak4_calls());
	}) != NOTIFY_STATUS_OK) {
		notify_token = -1;
		snprintf(install_error, sizeof(install_error),
		    "Cannot watch panel fade notifications");
		return 0;
	}
	return 1;
}

static void
collect_windows(void)
{
	CFMessagePortRef host;
	CFDataRef response = NULL;
	SInt32 result;

	register_windows_bytes(NULL, 0);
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
publish_overview(int active)
{
	uint64_t state;

	if (overview_token < 0)
		return;
	state = (uint64_t)(uint32_t)getpid() << 32 | !!active;
	if (notify_set_state(overview_token, state) == NOTIFY_STATUS_OK) {
		char name[128];

		snprintf(name, sizeof(name), MAK4_FADE_OVERVIEW_NAME, getuid());
		notify_post(name);
	}
}

static void
apply_fade(void *transaction, uint64_t space, float alpha, int is_clear)
{
	uint32_t ids[256];
	size_t i, count = 0;
	int want_active, transitioned;
	mak4_menubar_fade_observer observer;

	want_active = !is_clear && alpha < 0.99f;
	os_unfair_lock_lock(&state_lock);
	if (is_clear)
		clears++;
	else
		fades++;
	for (i = 0; i < window_count; i++) {
		if (!space || !windows[i].space || windows[i].space == space)
			ids[count++] = windows[i].id;
	}
	if (count) {
		if (!is_clear) {
			applied += count;
			if (alpha < min_alpha)
				min_alpha = alpha;
		}
		last_alpha = alpha;
	}
	transitioned = want_active != overview_active;
	overview_active = want_active;
	observer = overview_observer;
	os_unfair_lock_unlock(&state_lock);

	for (i = 0; i < count; i++)
		set_system_alpha(transaction, ids[i], alpha);
	if (transitioned) {
		publish_overview(want_active);
		if (observer)
			observer(want_active);
	}
	if (transitioned || is_clear)
		schedule_status_write();
}

static void
wrapped_set(void *transaction, uint64_t space, float alpha)
{
	dispatch_group_enter(mak4_calls());
	original_set(transaction, space, alpha);
	/* WindowManager encodes Optional<Double>.none as -1.0f to clear. */
	if (alpha < 0.0f) {
		apply_fade(transaction, space, 1.0f, 1);
	} else {
		float clamped = alpha > 1.0f ? 1.0f : alpha;

		apply_fade(transaction, space, clamped, 0);
	}
	dispatch_group_leave(mak4_calls());
}

static void
wrapped_clear(void *transaction)
{
	dispatch_group_enter(mak4_calls());
	original_clear(transaction);
	apply_fade(transaction, 0, 1.0f, 1);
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
		    "Cannot write import page: %d", (int)result);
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
		    "Cannot find menu-bar fade import slot");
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

static int
install_slots(int use_port)
{
	void *set, *clear;

	if (mak4_menubar_fade_active())
		return 1;
	install_error[0] = '\0';
	set = dlsym(RTLD_DEFAULT, "SLSTransactionSetMenuBarSystemOverrideAlpha");
	clear = dlsym(RTLD_DEFAULT,
	    "SLSTransactionClearMenuBarSystemOverrideAlphas");
	set_system_alpha = (set_system_alpha_fn)dlsym(RTLD_DEFAULT,
	    "SLSTransactionSetWindowSystemAlpha");
	if (!set || !clear || !set_system_alpha) {
		snprintf(install_error, sizeof(install_error),
		    "Missing SkyLight menu-bar fade symbols");
		return 0;
	}
	original_set = (set_override_fn)set;
	original_clear = (clear_overrides_fn)clear;
	if (use_port && !listen_fade())
		return 0;
	if (!listen_notify()) {
		if (use_port)
			release_registry();
		return 0;
	}
	if (use_port)
		collect_windows();
	if (!window_count)
		read_windows_file();
	if (!replace_slot(&set_slot, set, (void *)wrapped_set)) {
		release_notify();
		release_registry();
		return 0;
	}
	if (!replace_slot(&clear_slot, clear, (void *)wrapped_clear)) {
		write_slot(set_slot.address, set_slot.saved);
		set_slot.address = NULL;
		set_slot.saved = NULL;
		release_notify();
		release_registry();
		return 0;
	}
	status_enabled = !use_port;
	write_status_now();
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
	return install_slots(1);
}

int
mak4_menubar_fade_install_notify(void)
{
	int installed;
	char name[128];

	if (overview_token < 0) {
		snprintf(name, sizeof(name), MAK4_FADE_OVERVIEW_NAME, getuid());
		if (notify_register_check(name, &overview_token) != NOTIFY_STATUS_OK)
			overview_token = -1;
	}
	status_enabled = 1;
	installed = install_slots(0);
	if (installed)
		publish_overview(overview_active);
	write_status_now();
	return installed;
}

void
mak4_menubar_fade_set_observer(mak4_menubar_fade_observer observer)
{
	os_unfair_lock_lock(&state_lock);
	overview_observer = observer;
	os_unfair_lock_unlock(&state_lock);
}

void
mak4_menubar_fade_restore(void)
{
	int had_status = status_enabled;

	if (overview_token >= 0) {
		publish_overview(0);
		notify_cancel(overview_token);
		overview_token = -1;
	}

	if (set_slot.address)
		write_slot(set_slot.address, set_slot.saved);
	if (clear_slot.address)
		write_slot(clear_slot.address, clear_slot.saved);
	set_slot.address = NULL;
	set_slot.saved = NULL;
	clear_slot.address = NULL;
	clear_slot.saved = NULL;
	release_notify();
	release_registry();
	os_unfair_lock_lock(&state_lock);
	window_count = 0;
	overview_active = 0;
	fades = clears = applied = 0;
	last_alpha = min_alpha = 1.0f;
	os_unfair_lock_unlock(&state_lock);
	if (had_status)
		write_status_now();
	status_enabled = 0;
}

const char *
mak4_menubar_fade_error(void)
{
	return install_error;
}

void
mak4_menubar_fade_stats(struct mak4_menubar_fade_stats *out)
{
	os_unfair_lock_lock(&state_lock);
	out->active = mak4_menubar_fade_active();
	out->fades = fades;
	out->clears = clears;
	out->applied = applied;
	out->last_alpha = last_alpha;
	out->min_alpha = min_alpha;
	out->windows = window_count;
	os_unfair_lock_unlock(&state_lock);
}
