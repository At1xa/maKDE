/* End-to-end verification of the standalone self-extracting mak4 binary. */
#define _DARWIN_C_SOURCE

#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../src/util.h"
#include "helpers.h"

char *argv0 = "standalone-binary-test";

static int
run_isolated(const char *bin, const char *home, const char *tmp_dir,
             const char *work, char *const argv[], char **out, char **err)
{
	static const char *const drop[] = {
		"MAK4_ROOT",       "MAK4_DATA_DIR",      "XDG_DATA_HOME",
		"MAK4_VENDOR_DIR", "MAK4_RUNTIME_DIR",   "MAK4_SELF",
		"MAK4_CONFIG_DIR", "MAK4_MENU_CONFIG",   "MAK4_ROOT_SOCKET",
		"MAK4_PEAK",       "MAK4_PARTS",         "MAK4_RUN",
		"MAK4_VERBOSE",    "MAK4_ADMIN_REFUSED",
	};
	int p_out[2], p_err[2];
	size_t i;
	pid_t pid;

	CHECK(pipe(p_out) == 0 && pipe(p_err) == 0);
	fflush(NULL);
	pid = fork();
	CHECK(pid >= 0);
	if (!pid) {
		close(p_out[0]);
		close(p_err[0]);
		CHECK(dup2(p_out[1], STDOUT_FILENO) >= 0 &&
		      dup2(p_err[1], STDERR_FILENO) >= 0);
		close(p_out[1]);
		close(p_err[1]);
		for (i = 0; i < TEST_LEN(drop); i++)
			unsetenv(drop[i]);
		CHECK(setenv("HOME", home, 1) == 0);
		CHECK(setenv("TMPDIR", tmp_dir, 1) == 0);
		CHECK(setenv("PATH", "/usr/bin:/bin:/usr/sbin:/sbin", 1) == 0);
		CHECK(setenv("NO_COLOR", "1", 1) == 0);
		CHECK(chdir(work) == 0);
		execv(bin, argv);
		_exit(127);
	}
	close(p_out[1]);
	close(p_err[1]);
	*out = read_descriptor(p_out[0], 1);
	*err = read_descriptor(p_err[0], 1);
	close(p_out[0]);
	close(p_err[0]);
	return test_wait_pid(pid);
}

static void
find_single_runtime(const char *cache_dir, char *name_out, size_t name_sz,
                    char *dir_out, size_t dir_sz)
{
	DIR *dir;
	struct dirent *ent;
	int count = 0;

	dir = opendir(cache_dir);
	CHECK(dir != NULL);
	while ((ent = readdir(dir))) {
		if (!strcmp(ent->d_name, ".") || !strcmp(ent->d_name, ".."))
			continue;
		CHECK(strncmp(ent->d_name, ".stage.", 7) != 0);
		if (!strncmp(ent->d_name, "runtime-", 8)) {
			CHECK(snprintf(name_out, name_sz, "%s", ent->d_name) <
			      (int)name_sz);
			CHECK(snprintf(dir_out, dir_sz, "%s/%s", cache_dir,
			               ent->d_name) < (int)dir_sz);
			count++;
		}
	}
	closedir(dir);
	CHECK(count == 1);
}

static void
verify_extracted_tree(const char *runtime_dir, const char *home,
                      const char *tmp_dir, const char *work)
{
	static const char *const bins[] = {
		"build/mak4-root",          "build/mak4-runtime",
		"build/mak4-status-owners", "build/mak4-report",
		"build/appicon-core",       "build/foldericon-core",
		"build/dock-call",          "build/mak4-inject",
		"build/mak4-reclaim",       "build/mak4-windowserver",
		"build/window-buttons",     "build/mak4-thumbnail",
		"build/panel-session",      "build/panel-items",
		"build/menubar-bar",        "build/menubar-status",
		"build/top-windows",        "build/panel-export",
		"build/tasks-export",       "build/buttons-export",
		"build/aurorae-export",     "build/icon-export",
		"build/icon-lookup",        "build/svg-filter",
		"build/mak4-dockd",
	};
	static const char *const dylibs[] = {
		"build/overview-wallpaper.dylib",
		"build/dock-tile.dylib",
		"build/dock-background.dylib",
		"build/dock-services.dylib",
		"build/menubar.dylib",
		"build/finder-preview.dylib",
		"build/window-buttons.dylib",
		"build/menubar-bar.dylib",
		"build/menubar-status.dylib",
	};
	static const char *const files[] = {
		"config/panel.json",
		"config/menubar.json",
		"themes/oxygen.tsv",
		"profiles/macos14-settings.tsv",
		"assets/panel/pieces.tsv",
		"assets/panel/solid/pieces.tsv",
		"assets/tasks/pieces.tsv",
		"assets/buttons/close_active@2x.png",
		"assets/tray/colors",
		"assets/icons/places/folder/256.png",
	};
	static const char *const excluded[] = {
		"build/mak4",     "build/mak4-sync",  "build/mak4-hash",
		"assets/sources", "assets/.DS_Store", "assets/tasks/frames",
	};
	static const char *const signed_bins[] = {
		"build/mak4-root",
		"build/panel-items",
	};
	char path[PATH_MAX], *out, *err;
	struct stat st;
	size_t i;

	for (i = 0; i < TEST_LEN(bins); i++) {
		CHECK(snprintf(path, sizeof(path), "%s/%s", runtime_dir,
		               bins[i]) < (int)sizeof(path));
		CHECK(lstat(path, &st) == 0 && S_ISREG(st.st_mode));
		CHECK((st.st_mode & 0111) != 0);
	}
	for (i = 0; i < TEST_LEN(dylibs); i++) {
		CHECK(snprintf(path, sizeof(path), "%s/%s", runtime_dir,
		               dylibs[i]) < (int)sizeof(path));
		CHECK(lstat(path, &st) == 0 && S_ISREG(st.st_mode) &&
		      st.st_size > 0);
	}
	for (i = 0; i < TEST_LEN(files); i++)
		CHECK(test_is_filef(runtime_dir, files[i]));
	for (i = 0; i < TEST_LEN(excluded); i++)
		CHECK(test_absentf(runtime_dir, excluded[i]));
	for (i = 0; i < TEST_LEN(signed_bins); i++) {
		CHECK(snprintf(path, sizeof(path), "%s/%s", runtime_dir,
		               signed_bins[i]) < (int)sizeof(path));
		CHECK(run_isolated("/usr/bin/codesign", home, tmp_dir, work,
		                   (char *[]){ "codesign", "-v", path, NULL },
		                   &out, &err) == 0);
		free(out);
		free(err);
	}
}

int
main(int argc, char **argv)
{
	char tmp[PATH_MAX], bin[PATH_MAX], home[PATH_MAX], home2[PATH_MAX];
	char tmp_dir[PATH_MAX], work[PATH_MAX], cache[PATH_MAX];
	char cache2[PATH_MAX], rname[64], rdir[PATH_MAX], rname2[64];
	char rdir2[PATH_MAX], ready[PATH_MAX], want_ver[64];
	struct stat ready_before, ready_after;
	char *out, *err;
	int rc;

	if (argc < 2) {
		fprintf(stderr, "usage: %s MAK4_BIN\n", argv[0]);
		return 1;
	}
	CHECK(access(argv[1], X_OK) == 0);
	test_mkdtemp(tmp, sizeof(tmp), "mak4-standalone");
	CHECK(snprintf(bin, sizeof(bin), "%s/bin/mak4", tmp) <
	      (int)sizeof(bin));
	CHECK(snprintf(home, sizeof(home), "%s/home", tmp) <
	      (int)sizeof(home));
	CHECK(snprintf(home2, sizeof(home2), "%s/home2", tmp) <
	      (int)sizeof(home2));
	CHECK(snprintf(tmp_dir, sizeof(tmp_dir), "%s/tmp", tmp) <
	      (int)sizeof(tmp_dir));
	CHECK(snprintf(work, sizeof(work), "%s/work", tmp) <
	      (int)sizeof(work));
	mkdir_p(home);
	mkdir_p(home2);
	mkdir_p(tmp_dir);
	mkdir_p(work);
	{
		char *bindir = pathf("%s/bin", tmp);

		mkdir_p(bindir);
		free(bindir);
	}
	CHECK(mak4_copy_file(argv[1], bin, 0755) == 0);

	/* 1. Initial invocation extracts embedded bundle into cache. */
	rc = run_isolated(bin, home, tmp_dir, work,
	                  (char *[]){ "./mak4", "help", NULL }, &out, &err);
	CHECK(rc == 0 && !*err);
	CHECK(strstr(out, "usage: mak4 ") &&
	      !strstr(out, "   build            "));
	free(out);
	free(err);

	CHECK(snprintf(cache, sizeof(cache), "%s/Library/Caches/mak4", home) <
	      (int)sizeof(cache));
	find_single_runtime(cache, rname, sizeof(rname), rdir, sizeof(rdir));
	CHECK(snprintf(ready, sizeof(ready), "%s/.ready", rdir) <
	      (int)sizeof(ready));
	CHECK(lstat(ready, &ready_before) == 0 &&
	      S_ISREG(ready_before.st_mode));
	verify_extracted_tree(rdir, home, tmp_dir, work);

	/* 2. Version prints first 12 hex digits of embedded bundle SHA-256. */
	CHECK(strlen(rname) == 8 + 16);
	snprintf(want_ver, sizeof(want_ver), "mak4 %.12s\n", rname + 8);
	rc = run_isolated(bin, home, tmp_dir, work,
	                  (char *[]){ "./mak4", "-V", NULL }, &out, &err);
	CHECK(rc == 0 && !*err && !strcmp(out, want_ver));
	free(out);
	free(err);

	/* 3. Status, theme list, theme status and removed build command. */
	rc = run_isolated(bin, home, tmp_dir, work,
	                  (char *[]){ "./mak4", "status", NULL }, &out, &err);
	CHECK(strstr(out, "Panel") && strstr(out, "Admin helper"));
	CHECK(rc == 0 || strstr(out, "native menu bar is missing") != NULL);
	free(out);
	free(err);

	rc = run_isolated(bin, home, tmp_dir, work,
	                  (char *[]){ "./mak4", "theme", "list", NULL }, &out,
	                  &err);
	CHECK(rc == 0 && !*err && strstr(out, "oxygen") &&
	      strstr(out, "breeze") && strstr(out, "breeze-dark"));
	free(out);
	free(err);

	rc = run_isolated(bin, home, tmp_dir, work,
	                  (char *[]){ "./mak4", "theme", "status", NULL },
	                  &out, &err);
	CHECK(rc == 0 && !*err && strstr(out, "Theme: oxygen") &&
	      strstr(out, rdir) && strstr(out, "(bundled)"));
	free(out);
	free(err);

	rc = run_isolated(bin, home, tmp_dir, work,
	                  (char *[]){ "./mak4", "build", NULL }, &out, &err);
	CHECK(rc != 0 && !*out && strstr(err, "unknown command 'build'"));
	free(out);
	free(err);

	/* 4. Subsequent runs reuse cached runtime without re-extracting. */
	find_single_runtime(cache, rname2, sizeof(rname2), rdir2,
	                    sizeof(rdir2));
	CHECK(!strcmp(rdir, rdir2));
	CHECK(lstat(ready, &ready_after) == 0);
	CHECK(ready_before.st_ino == ready_after.st_ino &&
	      ready_before.st_mtimespec.tv_sec ==
	              ready_after.st_mtimespec.tv_sec &&
	      ready_before.st_mtimespec.tv_nsec ==
	              ready_after.st_mtimespec.tv_nsec);

	/* 5. Stale unreferenced sibling runtime-* is pruned on extraction. */
	CHECK(snprintf(cache2, sizeof(cache2), "%s/Library/Caches/mak4",
	               home2) < (int)sizeof(cache2));
	test_write_textf(cache2, "runtime-0000000000000000/stale.txt",
	                 "stale\n");
	rc = run_isolated(bin, home2, tmp_dir, work,
	                  (char *[]){ "./mak4", "help", NULL }, &out, &err);
	CHECK(rc == 0 && !*err);
	free(out);
	free(err);
	CHECK(test_absentf(cache2, "runtime-0000000000000000"));
	find_single_runtime(cache2, rname2, sizeof(rname2), rdir2,
	                    sizeof(rdir2));
	CHECK(!strcmp(rname, rname2));

	CHECK(chdir("/") == 0);
	mak4_remove_tree(tmp, 1);
	puts("PASS: standalone mak4 binary self-extracts, validates "
	     "signatures and reuses cache");
	return 0;
}
