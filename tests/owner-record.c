#include "helpers.h"
#include <CoreFoundation/CoreFoundation.h>
#include <libproc.h>
#include <mach-o/dyld.h>
#include <pthread.h>
#include <sched.h>
#include <spawn.h>
#include <stdint.h>
#include <sys/event.h>
#include <sys/proc_info.h>
#include <sys/stat.h>
#include "../src/util.h"
#include "../src/config.h"
#include "../src/menubar/owner-ctl.h"

extern char **environ;

struct writer_ctx {
	const char *directory;
	struct mkd_owner owner;
	const char *lib;
};

static void *
owner_writer_worker(void *arg)
{
	struct writer_ctx *w = arg;
	size_t i;

	for (i = 0; i < 100; i++)
		CHECK(!mkd_owner_write(w->directory, &w->owner,
		                       i % 2 ? w->lib : "/other-runtime"));
	return NULL;
}

static int
state(const char *directory, int pid, struct mkd_owner *owner)
{
	return mkd_owner_read(directory, "rt", pid, owner);
}

static CFTypeRef
read_json_file(const char *path)
{
	char *raw = test_read_alloc(path, NULL);
	CFTypeRef obj = mkd_json_decode(raw);

	free(raw);
	return obj;
}

static enum mkd_owner_verdict
expected_verdict(enum mkd_owner_state st, const char *verb, int unl)
{
	int un = st == MKD_OWNER_UNRECORDED || st == MKD_OWNER_STALE;

	if (st == MKD_OWNER_EXITED)
		return MKD_OWNER_GONE;
	if (!strcmp(verb, "restore"))
		return (un || unl) ? MKD_OWNER_NATIVE : MKD_OWNER_FAIL;
	return MKD_OWNER_FAIL;
}

/* Exhaustive 40-cell truth table for mkd_owner_unsent(state, verb, unl). */
static void
test_unsent_truth_table(void)
{
	static const enum mkd_owner_state states[] = {
		MKD_OWNER_INVALID, MKD_OWNER_EXITED, MKD_OWNER_UNRECORDED,
		MKD_OWNER_STALE, MKD_OWNER_LOADED
	};
	static const char *const verbs[] = { "restore", "set", "verify", "" };
	size_t si, vi;
	int unl;

	for (si = 0; si < TEST_LEN(states); si++) {
		for (vi = 0; vi < TEST_LEN(verbs); vi++) {
			for (unl = 0; unl <= 1; unl++) {
				struct mkd_owner o = { 0 };
				enum mkd_owner_verdict got, want;

				o.pid = getpid();
				o.state = states[si];
				want = expected_verdict(states[si], verbs[vi],
				                        unl);
				got = mkd_owner_unsent(&o, verbs[vi], unl);
				CHECK(got == want);
			}
		}
	}
}

/* Unified config.json fallback and partial panel merge over defaults. */
static void
test_style_config_merge(void)
{
	char root[PATH_MAX], stdir[PATH_MAX], bar_path[PATH_MAX];
	char item_path[PATH_MAX], err[512] = "";
	CFTypeRef cfg, th_val;
	int thickness = 0;

	test_mkdtemp(root, sizeof(root), "mkd-style");
	REQUIRE(snprintf(stdir, sizeof(stdir), "%s/state", root) <
	                (int)sizeof(stdir),
	        "state path too long");
	REQUIRE(snprintf(bar_path, sizeof(bar_path), "%s/bar.json", stdir) <
	                (int)sizeof(bar_path),
	        "bar path too long");
	test_mkdir_p(stdir);

	test_write_textf(root, "config/panel.json",
	                 "{\"integrated\":true,\"thickness\":48,"
	                 "\"panelAssets\":\"/unused\"}\n");
	test_write_textf(root, "config.json",
	                 "{\"theme\":\"oxygen\",\"windowButtons\":{"
	                 "\"enabled\":true}}\n");
	snprintf(item_path, sizeof(item_path), "%s/config.json", root);
	setenv("MKD_MENU_CONFIG", item_path, 1);
	REQUIRE(mkd_title_copy_style(root, stdir, "/config/menubar.json",
	                             "bar.json", err, sizeof(err)) == 0,
	        err[0] ? err : "config.json fallback failed");
	cfg = read_json_file(bar_path);
	REQUIRE(cfg && CFGetTypeID(cfg) == CFDictionaryGetTypeID() &&
	                mkd_json_bool(cfg, "integrated", 0) == 1 &&
	                !mkd_json_get(cfg, "panelAssets"),
	        "config.json without panel lost integrated=true or kept "
	        "panelAssets");
	CFRelease(cfg);

	test_write_textf(root, "config.json",
	                 "{\"panel\":{\"thickness\":64}}\n");
	REQUIRE(mkd_title_copy_style(root, stdir, "/config/menubar.json",
	                             "bar.json", err, sizeof(err)) == 0,
	        err[0] ? err : "partial config.json merge failed");
	cfg = read_json_file(bar_path);
	th_val = cfg ? mkd_json_get(cfg, "thickness") : NULL;
	REQUIRE(cfg && CFGetTypeID(cfg) == CFDictionaryGetTypeID() &&
	                mkd_json_bool(cfg, "integrated", 0) == 1 && th_val &&
	                CFGetTypeID(th_val) == CFNumberGetTypeID() &&
	                CFNumberGetValue((CFNumberRef)th_val, kCFNumberIntType,
	                                 &thickness) &&
	                thickness == 64,
	        "partial config.json panel did not merge with defaults");
	CFRelease(cfg);
	unsetenv("MKD_MENU_CONFIG");
	test_rmtree(root);
}

static int
run_owner_record(void)
{
	struct proc_bsdinfo info;
	struct mkd_owner owner;
	struct writer_ctx wctx;
	pthread_t writer_th;
	char directory[PATH_MAX], path[256], lib[256], birth[512];
	char self_path[PATH_MAX];
	uint32_t psz = (uint32_t)sizeof(self_path);
	posix_spawn_file_actions_t fa;
	char *args[3];
	pid_t child;
	int pid = getpid(), gate[2], kq;
	struct kevent kev, ev;
	struct timespec ts = { 5, 0 };
	static const char *const invalid[] = { "-1.0\n",
	                                       "+1.0\n",
	                                       "1.-1\n",
	                                       "1.1000000\n",
	                                       "0.0\n",
	                                       "18446744073709551615.0\n",
	                                       "18446744073709551616.0\n",
	                                       "18446744073709.551616\n",
	                                       "1.0 trailing\n",
	                                       "1.\n",
	                                       "",
	                                       "broken\n",
	                                       "1.0" };
	size_t i;
	DIR *listing;
	struct dirent *entry;
	unsigned files = 0;

	test_unsent_truth_table();

	test_mkdtemp(directory, sizeof(directory), "mkd-owner-record");
	snprintf(path, sizeof(path), "%s/%d.loaded", directory, pid);
	snprintf(lib, sizeof(lib), "%s/rt-abc.dylib", directory);
	CHECK(state(directory, pid, &owner) == MKD_OWNER_UNRECORDED);
	CHECK(mkd_owner_unsent(&owner, "restore", 0) == MKD_OWNER_NATIVE);
	CHECK(proc_pidinfo(pid, PROC_PIDTBSDINFO, 0, &info, sizeof(info)) ==
	      sizeof(info));
	CHECK(owner.birth == info.pbi_start_tvsec * UINT64_C(1000000) +
	                             info.pbi_start_tvusec);
	snprintf(birth, sizeof(birth), "%llu.%llu\n/runtime\n",
	         info.pbi_start_tvsec, info.pbi_start_tvusec);
	test_write_text(path, birth);
	CHECK(state(directory, pid, &owner) == MKD_OWNER_LOADED &&
	      !*owner.runtime);
	CHECK(mkd_owner_unsent(&owner, "restore", 0) == MKD_OWNER_FAIL);
	CHECK(mkd_owner_unsent(&owner, "restore", 1) == MKD_OWNER_NATIVE);
	CHECK(mkd_owner_unsent(&owner, "set", 0) == MKD_OWNER_FAIL);
	test_write_text(lib, "");
	snprintf(birth, sizeof(birth), "%llu.%llu\n%s\n", info.pbi_start_tvsec,
	         info.pbi_start_tvusec, lib);
	test_write_text(path, birth);
	CHECK(state(directory, pid, &owner) == MKD_OWNER_LOADED &&
	      !strcmp(owner.runtime, lib));
	wctx.directory = directory;
	wctx.owner = owner;
	wctx.lib = lib;
	CHECK(pthread_create(&writer_th, NULL, owner_writer_worker, &wctx) ==
	      0);
	for (i = 0; i < 200; i++)
		CHECK(state(directory, pid, &owner) == MKD_OWNER_LOADED);
	CHECK(pthread_join(writer_th, NULL) == 0);
	CHECK(!mkd_owner_write(directory, &owner, lib));
	CHECK(state(directory, pid, &owner) == MKD_OWNER_LOADED &&
	      !strcmp(owner.runtime, lib));
	CHECK(mkd_owner_write(directory, &owner, "bad\npath") < 0 &&
	      errno == EINVAL);
	CHECK(state(directory, pid, &owner) == MKD_OWNER_LOADED &&
	      !strcmp(owner.runtime, lib));
	CHECK(!mkd_owner_write(directory, &owner, "/other-runtime"));
	CHECK(state(directory, pid, &owner) == MKD_OWNER_LOADED &&
	      !*owner.runtime);
	for (i = 0; i < TEST_LEN(invalid); i++) {
		test_write_text(path, invalid[i]);
		CHECK(state(directory, pid, &owner) == MKD_OWNER_INVALID);
		if (i == 11)
			CHECK(mkd_owner_unsent(&owner, "set", 0) ==
			      MKD_OWNER_FAIL);
	}
	test_write_text(path, "18446744073709.551615\n/old-runtime\n");
	CHECK(state(directory, pid, &owner) == MKD_OWNER_STALE);
	test_write_text(path, "1.0\n/old-runtime\n");
	CHECK(state(directory, pid, &owner) == MKD_OWNER_STALE);
	CHECK(mkd_owner_unsent(&owner, "set", 0) == MKD_OWNER_FAIL);
	CHECK(mkd_owner_unsent(&owner, "set", 1) == MKD_OWNER_FAIL);

	/* Deterministic zombie detection via kevent(EVFILT_PROC), zero fork.
	 */
	CHECK(_NSGetExecutablePath(self_path, &psz) == 0);
	CHECK(pipe(gate) == 0);
	CHECK(posix_spawn_file_actions_init(&fa) == 0 &&
	      posix_spawn_file_actions_adddup2(&fa, gate[0], STDIN_FILENO) ==
	              0);
	if (gate[0] != STDIN_FILENO)
		CHECK(posix_spawn_file_actions_addclose(&fa, gate[0]) == 0);
	CHECK(posix_spawn_file_actions_addclose(&fa, gate[1]) == 0);
	args[0] = self_path;
	args[1] = "--owner-zombie-child";
	args[2] = NULL;
	CHECK(posix_spawn(&child, self_path, &fa, NULL, args, environ) == 0);
	posix_spawn_file_actions_destroy(&fa);
	close(gate[0]);
	kq = kqueue();
	CHECK(kq >= 0);
	EV_SET(&kev, (uintptr_t)child, EVFILT_PROC, EV_ADD | EV_ONESHOT,
	       NOTE_EXIT, 0, NULL);
	CHECK(kevent(kq, &kev, 1, NULL, 0, NULL) == 0);
	close(gate[1]);
	CHECK(kevent(kq, NULL, 0, &ev, 1, &ts) == 1 &&
	      (ev.fflags & NOTE_EXIT));
	close(kq);
	CHECK(mkd_owner_wait_exit(child));
	while (state(directory, child, &owner) != MKD_OWNER_EXITED)
		sched_yield();
	CHECK(mkd_owner_unsent(&owner, "set", 0) == MKD_OWNER_GONE);
	CHECK(waitpid(child, NULL, 0) == child && mkd_owner_wait_exit(child));
	CHECK(state(directory, child, &owner) == MKD_OWNER_EXITED);

	CHECK(!unlink(path) && !mkdir(path, 0700));
	owner.pid = pid;
	owner.birth = 1;
	CHECK(mkd_owner_write(directory, &owner, lib) < 0 && !rmdir(path));
	CHECK((listing = opendir(directory)) != NULL);
	while ((entry = readdir(listing)))
		if (strcmp(entry->d_name, ".") && strcmp(entry->d_name, ".."))
			files++;
	CHECK(!closedir(listing) && files == 1 && !unlink(lib) &&
	      !rmdir(directory));

	test_style_config_merge();

	puts("PASS: owner records, 40-cell unsent truth table, kevent zombie "
	     "detection and pure-C style-cache/config.json merge");
	return 0;
}

MKD_OWNER_RECORD_MAIN(run_owner_record)
