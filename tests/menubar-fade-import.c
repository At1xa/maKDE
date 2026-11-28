#include "helpers.h"
#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>

static uid_t fixture_uid(void) { return 1200000 + (uid_t)getpid(); }
#define getuid fixture_uid
#include "../src/dock/fade-channel.c"
#include "../src/dock/menubar-fade.c"
#undef getuid

extern void SLSTransactionSetMenuBarSystemOverrideAlpha(void *, uint64_t, float);
extern void SLSTransactionClearMenuBarSystemOverrideAlphas(void *);

#undef CHECK
#define CHECK(e) CHECKF((e), "failed %s (%s)", #e, mak4_menubar_fade_error())

static int sets, clears_seen, window_calls;
static float window_alpha;
static void native_set(void *tx, uint64_t space, float alpha) { CHECK(tx == (void *)1 && space == 42 && alpha == 0.25f); sets++; }
static void native_clear(void *tx) { CHECK(tx == (void *)1); clears_seen++; }
static void window_set(void *tx, uint32_t window, float alpha) { CHECK(tx == (void *)1 && window == 101); window_calls++; window_alpha = alpha; }

int main(void) {
	set_override_fn saved_set;
	clear_overrides_fn saved_clear;
	struct mak4_menubar_fade_stats stats;
	char dir[PATH_MAX], path[PATH_MAX];
	const struct mach_header_64 *header = (const struct mach_header_64 *)_dyld_get_image_header(0);
	unsigned long stub_size, got_size;
	unsigned char *stubs = getsectiondata(header, "__TEXT", "__auth_stubs", &stub_size);
	unsigned char *got = getsectiondata(header, "__DATA_CONST", "__auth_got", &got_size);
	unsigned char *saved_stubs, *saved_got;

	test_mkdtemp(dir, sizeof(dir), "mak4-fade-import");
	CHECK(!setenv("MAK4_PANEL_FADE_DIR", dir, 1) && stubs && got && stub_size && got_size);
	saved_stubs = malloc(stub_size); saved_got = malloc(got_size);
	CHECK(saved_stubs && saved_got);
	memcpy(saved_stubs, stubs, stub_size); memcpy(saved_got, got, got_size);
	CHECK(mak4_menubar_fade_install() && mak4_menubar_fade_active());
	saved_set = original_set; saved_clear = original_clear;
	original_set = native_set; original_clear = native_clear;
	set_system_alpha = window_set; status_enabled = 0;
	register_windows_bytes("101 42\n", 7);
	SLSTransactionSetMenuBarSystemOverrideAlpha((void *)1, 42, 0.25f);
	CHECK(sets == 1 && window_calls == 1 && window_alpha == 0.25f);
	SLSTransactionClearMenuBarSystemOverrideAlphas((void *)1);
	CHECK(clears_seen == 1 && window_calls == 2 && window_alpha == 1.0f);
	mak4_menubar_fade_stats(&stats);
	CHECK(stats.fades == 1 && stats.clears == 1 && stats.applied == 1);
	original_set = saved_set; original_clear = saved_clear;
	mak4_menubar_fade_restore();
	CHECK(!mak4_menubar_fade_active() && !memcmp(stubs, saved_stubs, stub_size) && !memcmp(got, saved_got, got_size));
	free(saved_stubs); free(saved_got);
	CHECK(mak4_fade_channel_path(path, sizeof(path), "panel-fade.status") && !unlink(path) && !rmdir(dir));
	puts("PASS: authenticated menu-bar imports install, dispatch and restore");
	return 0;
}
