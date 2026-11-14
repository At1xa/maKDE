#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <math.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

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
	entry->pw_dir = "/private/tmp/mak4-account-home";
	*result = entry;
	return 0;
}

#define getpwuid_r fixture_user
#define getuid fixture_uid
#include "../src/dock/fade-channel.c"
#include "../src/dock/menubar-fade.c"
#undef getuid
#undef getpwuid_r

#define CHECK(e) do { if (!(e)) { \
	fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #e); \
	exit(1); \
} } while (0)

struct alpha_call {
	void *tx;
	uint32_t window;
	float alpha;
};

static void *orig_set_tx;
static uint64_t orig_set_space;
static float orig_set_alpha;
static int orig_set_calls;
static int orig_clear_calls;
static struct alpha_call alpha_calls[32];
static size_t alpha_call_count;
static int observer_states[16];
static size_t observer_count;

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
	if (alpha_call_count < 32) {
		alpha_calls[alpha_call_count].tx = tx;
		alpha_calls[alpha_call_count].window = window;
		alpha_calls[alpha_call_count].alpha = alpha;
	}
	alpha_call_count++;
}

static void
record_observer(int active)
{
	if (observer_count < 16)
		observer_states[observer_count++] = active;
}

static void
pump(void)
{
	CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.1, 0);
}

int
main(void)
{
	char dir[] = "/tmp/mak4-menubar-fade-test.XXXXXX";
	char buf[256], status_path[PATH_MAX];
	size_t length = 0;
	uint64_t transition_state;
	struct mak4_menubar_fade_stats stats;
	void *tx = (void *)(uintptr_t)0x1234;
	FILE *fp;

	CHECK(!unsetenv("MAK4_PANEL_FADE_DIR"));
	CHECK(!setenv("TMPDIR", "/private/tmp/mak4-shared///", 1));
	CHECK(mak4_fade_channel_path(status_path, sizeof(status_path),
	    "panel-fade.txt"));
	CHECK(!strcmp(status_path,
	    "/private/tmp/mak4-account-home/Library/Application Support/"
	    "com.apple.windowmanager/mak4/panel-fade.txt"));
	CHECK(mkdtemp(dir) != NULL);
	CHECK(setenv("MAK4_PANEL_FADE_DIR", dir, 1) == 0);

	/* Test binary lacks SkyLight auth_got slots: install_notify fails cleanly. */
	CHECK(!mak4_menubar_fade_install_notify());
	CHECK(!mak4_menubar_fade_active());
	CHECK(notify_token == -1);
	CHECK(mak4_menubar_fade_error()[0] != '\0');
	CHECK(mak4_fade_channel_path(status_path, sizeof(status_path),
	    "panel-fade.status"));
	fp = fopen(status_path, "r");
	CHECK(fp != NULL);
	CHECK(fgets(buf, sizeof(buf), fp) != NULL);
	fclose(fp);
	CHECK(strstr(buf, "active=0") != NULL);
	CHECK(strstr(buf, mak4_menubar_fade_error()) != NULL);

	/* Channel publish + libnotify delivery updates windows[] and status file. */
	original_set = fake_original_set;
	original_clear = fake_original_clear;
	set_system_alpha = fake_set_system_alpha;
	status_enabled = 1;
	mak4_menubar_fade_set_observer(record_observer);
	CHECK(listen_notify());
	CHECK(mak4_fade_channel_publish("101 10\n202 20\n0 30\n303 0\n", 24));
	pump();
	mak4_menubar_fade_stats(&stats);
	CHECK(stats.windows == 2);
	CHECK(mak4_fade_channel_read(buf, sizeof(buf), &length));
	CHECK(length == 24);

	/* Fade on space 10 only touches window 101. */
	wrapped_set(tx, 10, 0.4f);
	CHECK(orig_set_calls == 1 && orig_set_tx == tx &&
	    orig_set_space == 10 && fabsf(orig_set_alpha - 0.4f) < 1e-6f);
	CHECK(alpha_call_count == 1 && alpha_calls[0].window == 101 &&
	    fabsf(alpha_calls[0].alpha - 0.4f) < 1e-6f);
	CHECK(observer_count == 1 && observer_states[0] == 1);
	CHECK(!notify_get_state(overview_token, &transition_state));
	CHECK(transition_state == ((uint64_t)(uint32_t)getpid() << 32 | 1));
	mak4_menubar_fade_stats(&stats);
	CHECK(stats.fades == 1 && stats.clears == 0 && stats.applied == 1);
	CHECK(fabsf(stats.last_alpha - 0.4f) < 1e-6f);
	CHECK(fabsf(stats.min_alpha - 0.4f) < 1e-6f);

	/* Full fade to 0.0 on space 10. */
	wrapped_set(tx, 10, 0.0f);
	CHECK(alpha_call_count == 2 && alpha_calls[1].window == 101 &&
	    alpha_calls[1].alpha == 0.0f);
	mak4_menubar_fade_stats(&stats);
	CHECK(stats.fades == 2 && stats.min_alpha == 0.0f);
	CHECK(observer_count == 1);

	/* WindowManager clear: negative alpha (-1.0f) restores panel to 1.0f. */
	wrapped_set(tx, 10, -1.0f);
	CHECK(orig_set_calls == 3 && orig_set_alpha == -1.0f);
	CHECK(alpha_call_count == 3 && alpha_calls[2].window == 101 &&
	    alpha_calls[2].alpha == 1.0f);
	CHECK(observer_count == 2 && observer_states[1] == 0);
	CHECK(!notify_get_state(overview_token, &transition_state));
	CHECK(transition_state == (uint64_t)(uint32_t)getpid() << 32);
	mak4_menubar_fade_stats(&stats);
	CHECK(stats.fades == 2 && stats.clears == 1 && stats.applied == 2);
	CHECK(stats.last_alpha == 1.0f && stats.min_alpha == 0.0f);

	/* Explicit clear touches all spaces. */
	wrapped_clear(tx);
	CHECK(orig_clear_calls == 1);
	CHECK(alpha_call_count == 5);
	CHECK(alpha_calls[3].window == 101 && alpha_calls[3].alpha == 1.0f);
	CHECK(alpha_calls[4].window == 202 && alpha_calls[4].alpha == 1.0f);
	CHECK(observer_count == 2 && observer_states[1] == 0);
	mak4_menubar_fade_stats(&stats);
	CHECK(stats.clears == 2 && stats.last_alpha == 1.0f);

	/* Async status write lands in panel-fade.status. */
	pump();
	CHECK(mak4_fade_channel_path(status_path, sizeof(status_path),
	    "panel-fade.status"));
	fp = fopen(status_path, "r");
	CHECK(fp != NULL);
	CHECK(fgets(buf, sizeof(buf), fp) != NULL);
	fclose(fp);
	CHECK(strstr(buf, "fades=2 clears=2 applied=2") != NULL);

	/* Empty publish clears tracked windows. */
	CHECK(mak4_fade_channel_publish("", 0));
	pump();
	mak4_menubar_fade_stats(&stats);
	CHECK(stats.windows == 0);

	mak4_menubar_fade_restore();
	CHECK(notify_token == -1);
	unlink(status_path);
	CHECK(mak4_fade_channel_path(status_path, sizeof(status_path),
	    "panel-fade.txt"));
	unlink(status_path);
	rmdir(dir);
	puts("PASS: menubar fade channel, negative-alpha clear and stats");
	return 0;
}
