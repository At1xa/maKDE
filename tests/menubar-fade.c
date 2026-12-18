#define TEST_FOUNDATION
#include <CoreFoundation/CoreFoundation.h>
#include "helpers.h"
#include <dispatch/dispatch.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <math.h>
#include <pwd.h>

static uid_t
fixture_uid(void)
{
	return 1100000 + (uid_t)getpid();
}
static int
fixture_user(uid_t uid, struct passwd *entry, char *buffer, size_t size,
             struct passwd **result)
{
	(void)uid;
	(void)buffer;
	(void)size;
	entry->pw_dir = "/private/tmp/mkd-account-home";
	*result = entry;
	return 0;
}

#define getpwuid_r fixture_user
#define getuid fixture_uid
#include "../src/dock/fade-channel.c"
#include "../src/dock/menubar-fade.c"
#undef getuid
#undef getpwuid_r

struct alpha_call {
	void *tx;
	uint32_t window;
	float alpha;
};

static void *orig_set_tx;
static uint64_t orig_set_space;
static float orig_set_alpha;
static int orig_set_calls, orig_clear_calls, tx_commit_calls;
static struct alpha_call alpha_calls[256];
static size_t alpha_call_count, observer_count;
static int observer_states[32];

static int
fake_main_conn(void)
{
	return 7;
}
static void *
fake_tx_create(int cid)
{
	CHECK(cid == 7);
	return (void *)CFRetain(kCFNull);
}
static int
fake_tx_commit(void *tx, int flags)
{
	CHECK(tx == (void *)kCFNull && flags == 0);
	tx_commit_calls++;
	return 0;
}
static void
fake_original_set(void *tx, uint64_t space, float alpha)
{
	orig_set_tx = tx;
	orig_set_space = space;
	orig_set_alpha = alpha;
	orig_set_calls++;
}
static void
fake_original_clear(void *tx)
{
	(void)tx;
	orig_clear_calls++;
}
static void
fake_set_system_alpha(void *tx, uint32_t window, float alpha)
{
	if (alpha_call_count < TEST_LEN(alpha_calls))
		alpha_calls[alpha_call_count] =
			(struct alpha_call){ tx, window, alpha };
	alpha_call_count++;
}
static void
record_observer(int active)
{
	if (observer_count < TEST_LEN(observer_states))
		observer_states[observer_count++] = active;
}

static int
windows_eq(void *ctx)
{
	size_t want = *(const size_t *)ctx;
	struct mkd_menubar_fade_stats st;

	mkd_menubar_fade_stats(&st);
	return st.windows == want;
}

static void
drain_main_once(void)
{
	static int done;

	done = 0;
	dispatch_async_f(dispatch_get_main_queue(), &done,
	                 (dispatch_function_t)test_runloop_signal);
	CFRunLoopRunInMode(kCFRunLoopDefaultMode, 1.0, false);
}

static int
wait_status_contains(const char *path, const char *needle)
{
	char buf[256];
	int attempt;

	for (attempt = 0; attempt < 20; attempt++) {
		drain_main_once();
		if (test_is_file(path)) {
			test_read_buf(path, buf, sizeof(buf));
			if (strstr(buf, needle))
				return 1;
		}
	}
	return 0;
}

static int
read_fade_status(const char *path, unsigned long *fades_out,
                 unsigned long *clears_out, unsigned long *applied_out,
                 double *alpha_out, size_t *wins_out)
{
	char buf[256];
	int pid = 0, act = 0;
	double min_a = 0.0;

	if (!test_is_file(path))
		return 0;
	test_read_buf(path, buf, sizeof(buf));
	return sscanf(buf,
	              "pid=%d active=%d fades=%lu clears=%lu applied=%lu "
	              "alpha=%lf minAlpha=%lf windows=%zu",
	              &pid, &act, fades_out, clears_out, applied_out,
	              alpha_out, &min_a, wins_out) == 8;
}

/* Synthetic missing-import & real auth_stubs/auth_got patch/restore check. */
static int cf_hook_hits;

static CFNumberType
fake_cf_num_type(CFNumberRef num)
{
	(void)num;
	cf_hook_hits++;
	return kCFNumberFloat64Type;
}

static void
test_import_page_contract(void)
{
	struct mach_header_64 synth;
	const struct mach_header_64 *header;
	unsigned long stub_size = 0, got_size = 0, sz = 0;
	unsigned char *stubs, *got, *saved_stubs, *saved_got;
	void **slot, *saved = NULL,
		     *local_slot = (void *)&test_import_page_contract;
	int32_t val = 42;
	CFNumberRef num;

	/* Synthetic Mach-O header with no sections has no auth_got/stubs. */
	memset(&synth, 0, sizeof(synth));
	synth.magic = MH_MAGIC_64;
	synth.cputype = CPU_TYPE_ARM64;
	synth.filetype = MH_EXECUTE;
	CHECK(!getsectiondata(&synth, "__DATA_CONST", "__auth_got", &sz));
	CHECK(!getsectiondata(&synth, "__TEXT", "__auth_stubs", &sz));

	/* Local non-imported symbol and non-got slot rejected cleanly. */
	CHECK(!import_page_find_slot((void *)&test_import_page_contract));
	CHECK(import_page_write(&local_slot, (void *)&fake_cf_num_type) ==
	      KERN_INVALID_ADDRESS);

	/* Direct CoreFoundation import: byte-exact patch & restore proof. */
	num = CFNumberCreate(NULL, kCFNumberSInt32Type, &val);
	CHECK(num != NULL);
	CHECK(CFNumberGetType(num) == kCFNumberSInt32Type);
	header = (const struct mach_header_64 *)_dyld_get_image_header(0);
	stubs = getsectiondata(header, "__TEXT", "__auth_stubs", &stub_size);
	got = getsectiondata(header, "__DATA_CONST", "__auth_got", &got_size);
	slot = import_page_find_slot((void *)CFNumberGetType);
	CHECK(stubs && got && stub_size && got_size && slot);
	saved_stubs = malloc(stub_size);
	saved_got = malloc(got_size);
	CHECK(saved_stubs && saved_got);
	memcpy(saved_stubs, stubs, stub_size);
	memcpy(saved_got, got, got_size);

	cf_hook_hits = 0;
	CHECK(import_page_redirect(slot, (void *)fake_cf_num_type, &saved) ==
	      KERN_SUCCESS);
	CHECK(CFNumberGetType(num) == kCFNumberFloat64Type &&
	      cf_hook_hits == 1);
	CHECK(import_page_write(slot, saved) == KERN_SUCCESS);
	CHECK(!memcmp(stubs, saved_stubs, stub_size) &&
	      !memcmp(got, saved_got, got_size));
	CHECK(CFNumberGetType(num) == kCFNumberSInt32Type &&
	      cf_hook_hits == 1);

	free(saved_stubs);
	free(saved_got);
	CFRelease(num);
}

/* --- Reference-model oracle for menubar-fade FSM --- */

enum {
	MAX_OR_WINS = 3
};
struct fade_oracle {
	uint32_t wids[MAX_OR_WINS];
	uint64_t reg_sp[MAX_OR_WINS]; /* 0 = not registered */
	uint64_t fad_sp[MAX_OR_WINS]; /* 0 = not faded */
	float alpha[MAX_OR_WINS];
	int ov_act;
};

static int
or_idx(const struct fade_oracle *o, uint32_t wid)
{
	int i;

	for (i = 0; i < MAX_OR_WINS; i++)
		if (o->wids[i] == wid)
			return i;
	return -1;
}

static void
or_sync_actual(struct fade_oracle *o, size_t from)
{
	size_t i;

	for (i = from; i < alpha_call_count; i++) {
		int idx = or_idx(o, alpha_calls[i].window);
		CHECK(idx >= 0);
		o->alpha[idx] = alpha_calls[i].alpha;
	}
}

static size_t
or_faded_count(const struct fade_oracle *o)
{
	size_t n = 0;
	int i;

	for (i = 0; i < MAX_OR_WINS; i++)
		if (o->fad_sp[i])
			n++;
	return n;
}

static void
or_publish(struct fade_oracle *o, const uint64_t sp[MAX_OR_WINS])
{
	char buf[128];
	size_t used = 0, base = alpha_call_count;
	int i;

	buf[0] = '\0';
	for (i = 0; i < MAX_OR_WINS; i++) {
		o->reg_sp[i] = sp[i];
		if (sp[i])
			used += (size_t)snprintf(
				buf + used, sizeof(buf) - used, "%u %llu\n",
				o->wids[i], (unsigned long long)sp[i]);
	}
	register_windows_bytes(buf, used);
	or_sync_actual(o, base);
	if (!o->ov_act) {
		for (i = 0; i < MAX_OR_WINS; i++)
			if (o->fad_sp[i] && o->reg_sp[i] != o->fad_sp[i]) {
				o->fad_sp[i] = 0;
				CHECK(o->alpha[i] == 1.0f);
			}
	}
	CHECK(fcnt == or_faded_count(o));
}

static void
or_set(struct fade_oracle *o, void *tx, uint64_t sp, float raw_al)
{
	size_t base = alpha_call_count;
	float al = raw_al < 0.0f ? 1.0f : (raw_al > 1.0f ? 1.0f : raw_al);
	int clr = raw_al < 0.0f;
	int want = !clr && al < 0.99f;
	int i;

	wrapped_set(tx, sp, raw_al);
	or_sync_actual(o, base);
	o->ov_act = want;
	if (want) {
		for (i = 0; i < MAX_OR_WINS; i++)
			if (o->reg_sp[i] && (!sp || o->reg_sp[i] == sp)) {
				o->fad_sp[i] = o->reg_sp[i];
				CHECK(fabsf(o->alpha[i] - al) < 1e-6f);
			}
	} else {
		for (i = 0; i < MAX_OR_WINS; i++) {
			int drop =
				o->fad_sp[i] && (!sp || o->fad_sp[i] == sp ||
				                 o->reg_sp[i] != o->fad_sp[i]);
			if (drop) {
				o->fad_sp[i] = 0;
				CHECK(o->alpha[i] == 1.0f);
			}
		}
	}
	CHECK(fcnt == or_faded_count(o));
}

static void
or_clear(struct fade_oracle *o, void *tx)
{
	size_t base = alpha_call_count;
	int i;

	wrapped_clear(tx);
	or_sync_actual(o, base);
	o->ov_act = 0;
	for (i = 0; i < MAX_OR_WINS; i++) {
		if (o->fad_sp[i] || o->reg_sp[i])
			CHECK(o->alpha[i] == 1.0f);
		o->fad_sp[i] = 0;
	}
	CHECK(fcnt == 0);
}

static void
or_restore(struct fade_oracle *o)
{
	size_t base = alpha_call_count;
	int i;

	mkd_menubar_fade_restore();
	or_sync_actual(o, base);
	for (i = 0; i < MAX_OR_WINS; i++) {
		if (o->fad_sp[i])
			CHECK(o->alpha[i] == 1.0f);
		o->fad_sp[i] = 0;
		o->reg_sp[i] = 0;
	}
	o->ov_act = 0;
	CHECK(fcnt == 0);
}

static void
test_fade_oracle(void *tx)
{
	struct fade_oracle o = {
		{ 101, 202, 303 }, { 0 }, { 0 }, { 1.0f, 1.0f, 1.0f }, 0
	};
	static const uint64_t p_two[3] = { 10, 20, 0 };
	static const uint64_t p_drop1[3] = { 0, 20, 0 };
	static const uint64_t p_reasgn[3] = { 30, 20, 0 };
	static const uint64_t p_only1[3] = { 10, 0, 0 };
	static const uint64_t p_three[3] = { 10, 20, 10 };
	static const uint64_t p_empty[3] = { 0, 0, 0 };
	int tc;

	/* 1. Dropped window during overview restores on negative-alpha clear.
	 */
	or_publish(&o, p_two);
	or_set(&o, tx, 10, 0.25f);
	or_publish(&o, p_drop1);
	or_set(&o, tx, 10, -1.0f);
	CHECK(fcnt == 0 && o.alpha[0] == 1.0f);

	/* 2. Dropped window during overview restores on wrapped_clear. */
	or_publish(&o, p_two);
	or_set(&o, tx, 10, 0.3f);
	or_publish(&o, p_drop1);
	or_clear(&o, tx);
	CHECK(fcnt == 0 && o.alpha[0] == 1.0f && o.alpha[1] == 1.0f);

	/* 3. Space-reassigned window restores on old space negative clear. */
	or_publish(&o, p_two);
	or_set(&o, tx, 10, 0.2f);
	or_publish(&o, p_reasgn);
	or_set(&o, tx, 10, -1.0f);
	CHECK(fcnt == 0 && o.alpha[0] == 1.0f);

	/* 4. Non-overview drop restores immediately via standalone tx_commit.
	 */
	or_publish(&o, p_two);
	tc = tx_commit_calls;
	or_set(&o, tx, 10, 0.2f);
	or_set(&o, tx, 20, 0.2f);
	or_set(&o, tx, 10, -1.0f);
	CHECK(fcnt == 1 && tx_commit_calls == tc);
	or_publish(&o, p_only1);
	CHECK(tx_commit_calls == tc + 1 && fcnt == 0 && o.alpha[1] == 1.0f);

	/* 5. Boundary alphas (0.0, 0.99, 1.0, 1.5, -1.0) on multi-window
	 * space. */
	or_publish(&o, p_three);
	or_set(&o, tx, 10, 0.5f);
	or_set(&o, tx, 10, 0.0f);
	or_set(&o, tx, 20, 0.4f);
	CHECK(fcnt == 3);
	/* al == 0.99f is non-want (>= 0.99f -> clears space 10 to 1.0f). */
	or_set(&o, tx, 10, 0.99f);
	CHECK(fcnt == 1 && o.alpha[0] == 1.0f && o.alpha[2] == 1.0f);
	/* al == 1.5f clamps to 1.0f and clears space 20. */
	or_set(&o, tx, 20, 1.5f);
	CHECK(fcnt == 0 && o.alpha[1] == 1.0f);

	/* 6. Empty publish clears tracked windows cleanly. */
	or_publish(&o, p_empty);
	CHECK(wcnt == 0 && fcnt == 0);

	/* 7. Restore clears remaining faded windows via standalone tx. */
	or_publish(&o, p_three);
	or_set(&o, tx, 10, 0.2f);
	or_set(&o, tx, 20, 0.5f);
	CHECK(fcnt == 3);
	tc = tx_commit_calls;
	or_restore(&o);
	CHECK(tx_commit_calls == tc + 1 && fcnt == 0 && o.alpha[0] == 1.0f &&
	      o.alpha[1] == 1.0f && o.alpha[2] == 1.0f);
}

MKD_SUITE_ENTRY(test_menubar_fade)
{
	const char *prev_tmp = getenv("TMPDIR");
	const char *prev_fade = getenv("MKD_PANEL_FADE_DIR");
	char saved_tmp[PATH_MAX], saved_fade[PATH_MAX];
	int had_tmp = 0, had_fade = 0;
	char dir[PATH_MAX], buf[256], status_path[PATH_MAX];
	size_t length = 0, want_wins = 2, st_wins = 0;
	unsigned long st_fades = 0, st_clears = 0, st_applied = 0;
	double st_alpha = 0.0;
	uint64_t transition_state;
	struct mkd_menubar_fade_stats stats;
	void *tx = (void *)(uintptr_t)0x1234;

	if (prev_tmp) {
		CHECK(snprintf(saved_tmp, sizeof(saved_tmp), "%s", prev_tmp) <
		      (int)sizeof(saved_tmp));
		had_tmp = 1;
	}
	if (prev_fade) {
		CHECK(snprintf(saved_fade, sizeof(saved_fade), "%s",
		               prev_fade) < (int)sizeof(saved_fade));
		had_fade = 1;
	}
	orig_set_calls = orig_clear_calls = tx_commit_calls = 0;
	alpha_call_count = observer_count = 0;

	test_import_page_contract();

	CHECK(!unsetenv("MKD_PANEL_FADE_DIR"));
	CHECK(!setenv("TMPDIR", "/private/tmp/mkd-shared///", 1));
	CHECK(mkd_fade_channel_path(status_path, sizeof(status_path),
	                            "panel-fade.txt"));
	CHECK(!strcmp(status_path,
	              "/private/tmp/mkd-account-home/Library/Application "
	              "Support/com.apple.windowmanager/makde/"
	              "panel-fade.txt"));
	test_mkdtemp(dir, sizeof(dir), "mkd-menubar-fade-test");
	CHECK(setenv("MKD_PANEL_FADE_DIR", dir, 1) == 0);

	/* Test binary lacks SkyLight auth_got slots: install fails cleanly. */
	CHECK(!mkd_menubar_fade_install() && !mkd_menubar_fade_active());
	CHECK(notify_token == -1 && mkd_menubar_fade_error()[0] != '\0');
	CHECK(mkd_fade_channel_path(status_path, sizeof(status_path),
	                            "panel-fade.status"));
	test_read_buf(status_path, buf, sizeof(buf));
	CHECK(strstr(buf, "active=0") &&
	      strstr(buf, mkd_menubar_fade_error()));

	/* Single event-driven libnotify check updates windows[] & status. */
	original_set = fake_original_set;
	original_clear = fake_original_clear;
	set_system_alpha = fake_set_system_alpha;
	main_conn = fake_main_conn;
	tx_create = fake_tx_create;
	tx_commit = fake_tx_commit;
	status_enabled = 1;
	mkd_menubar_fade_set_observer(record_observer);
	CHECK(listen_notify() &&
	      mkd_fade_channel_publish("101 10\n202 20\n0 30\n303 0\n", 24));
	CHECK(test_drain_runloop_until(windows_eq, &want_wins, 2.0));
	mkd_menubar_fade_stats(&stats);
	CHECK(stats.windows == 2 &&
	      mkd_fade_channel_read(buf, sizeof(buf), &length) &&
	      length == 24);
	/* Verify panel-fade.status initial alpha=1 after real notify_post. */
	CHECK(wait_status_contains(status_path, "windows=2"));
	CHECK(read_fade_status(status_path, &st_fades, &st_clears, &st_applied,
	                       &st_alpha, &st_wins) &&
	      st_fades == 0 && st_clears == 0 && st_applied == 0 &&
	      fabs(st_alpha - 1.0) < 1e-4 && st_wins == 2);

	/* Fade, full fade, negative-alpha clear, explicit clear & stats. */
	wrapped_set(tx, 10, 0.4f);
	CHECK(orig_set_calls == 1 && orig_set_tx == tx &&
	      orig_set_space == 10 && fabsf(orig_set_alpha - 0.4f) < 1e-6f);
	CHECK(alpha_call_count == 1 && alpha_calls[0].window == 101 &&
	      fabsf(alpha_calls[0].alpha - 0.4f) < 1e-6f);
	CHECK(observer_count == 1 && observer_states[0] == 1);
	CHECK(!notify_get_state(overview_token, &transition_state) &&
	      transition_state == ((uint64_t)(uint32_t)getpid() << 32 | 1));
	mkd_menubar_fade_stats(&stats);
	CHECK(stats.fades == 1 && stats.clears == 0 && stats.applied == 1);
	CHECK(fabsf(stats.last_alpha - 0.4f) < 1e-6f &&
	      fabsf(stats.min_alpha - 0.4f) < 1e-6f);
	/* panel-fade.status transitions to alpha < 0.99 (fades++, applied++).
	 */
	CHECK(wait_status_contains(status_path, "fades=1 clears=0 applied=1"));
	CHECK(read_fade_status(status_path, &st_fades, &st_clears, &st_applied,
	                       &st_alpha, &st_wins) &&
	      st_fades == 1 && st_clears == 0 && st_applied == 1 &&
	      st_alpha < 0.99 && st_wins == 2);

	wrapped_set(tx, 10, 0.0f);
	CHECK(alpha_call_count == 2 && alpha_calls[1].window == 101 &&
	      alpha_calls[1].alpha == 0.0f);
	mkd_menubar_fade_stats(&stats);
	CHECK(stats.fades == 2 && stats.min_alpha == 0.0f &&
	      observer_count == 1);

	wrapped_set(tx, 10, -1.0f);
	CHECK(orig_set_calls == 3 && orig_set_alpha == -1.0f);
	CHECK(alpha_call_count == 3 && alpha_calls[2].window == 101 &&
	      alpha_calls[2].alpha == 1.0f);
	CHECK(observer_count == 2 && observer_states[1] == 0);
	CHECK(!notify_get_state(overview_token, &transition_state) &&
	      transition_state == (uint64_t)(uint32_t)getpid() << 32);
	mkd_menubar_fade_stats(&stats);
	CHECK(stats.fades == 2 && stats.clears == 1 && stats.applied == 2);
	CHECK(stats.last_alpha == 1.0f && stats.min_alpha == 0.0f);
	/* panel-fade.status transitions back to alpha=1 (clears++). */
	CHECK(wait_status_contains(status_path, "fades=2 clears=1 applied=2"));
	CHECK(read_fade_status(status_path, &st_fades, &st_clears, &st_applied,
	                       &st_alpha, &st_wins) &&
	      st_fades == 2 && st_clears == 1 && st_applied == 2 &&
	      fabs(st_alpha - 1.0) < 1e-4 && st_wins == 2);

	wrapped_clear(tx);
	CHECK(orig_clear_calls == 1 && alpha_call_count == 5);
	CHECK(alpha_calls[3].window == 101 && alpha_calls[3].alpha == 1.0f);
	CHECK(alpha_calls[4].window == 202 && alpha_calls[4].alpha == 1.0f);
	CHECK(observer_count == 2 && observer_states[1] == 0);
	mkd_menubar_fade_stats(&stats);
	CHECK(stats.clears == 2 && stats.last_alpha == 1.0f);

	/* Async status write lands without sleeping. */
	CHECK(wait_status_contains(status_path, "fades=2 clears=2 applied=2"));

	/* Direct reference-model oracle sweep (0ms sleep). */
	alpha_call_count = 0;
	status_enabled = 0;
	test_fade_oracle(tx);
	CHECK(notify_token == -1);
	mkd_menubar_fade_set_observer(NULL);
	test_rmtree(dir);
	if (had_fade)
		CHECK(setenv("MKD_PANEL_FADE_DIR", saved_fade, 1) == 0);
	else
		CHECK(unsetenv("MKD_PANEL_FADE_DIR") == 0);
	if (had_tmp)
		CHECK(setenv("TMPDIR", saved_tmp, 1) == 0);
	else
		CHECK(unsetenv("TMPDIR") == 0);
	puts("PASS: import-page contract, event-driven fade channel and "
	     "reference-model oracle");
	return 0;
}
