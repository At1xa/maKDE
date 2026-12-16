/* End-to-end verification of the standalone self-extracting mkd binary. */
#define _DARWIN_C_SOURCE

#include <compression.h>
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <limits.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include "../src/bundle.h"
#include "../src/util.h"
#include "helpers.h"

char *argv0 = "standalone-binary-test";

typedef size_t (*decode_fn)(uint8_t *, size_t, const uint8_t *, size_t, void *,
                            compression_algorithm);

static int
run_isolated(const char *bin, const char *home, const char *tmp_dir,
             const char *work, char *const argv[], char **out, char **err)
{
	static const char *const drop[] = {
		"MKD_ROOT",         "MKD_DATA_DIR",    "XDG_DATA_HOME",
		"MKD_VENDOR_DIR",   "MKD_RUNTIME_DIR", "MKD_SELF",
		"MKD_CONFIG_DIR",   "XDG_CONFIG_HOME", "MKD_MENU_CONFIG",
		"MKD_ROOT_SOCKET",  "MKD_PEAK",        "MKD_PARTS",
		"MKD_RUN",          "MKD_VERBOSE",     "MKD_ADMIN_REFUSED",
		"MKD_TEST_OFFLINE",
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
verify_extracted_against_bundle(const char *bundle_path,
                                const char *runtime_dir, const char *home,
                                const char *tmp_dir, const char *work)
{
	static const char *const excluded[] = {
		"build/mkd",
		"assets",
		"themes",
		"profiles",
	};
	static const char *const signed_bins[] = {
		"build/mkd-root",
		"build/panel-items",
	};
	size_t bsz = 0, raw_len, dec_len, i;
	unsigned char *pkg, *raw;
	uint64_t off = 0;
	uint32_t count, idx;
	void *lib;
	decode_fn dec_fn;
	char path[PATH_MAX], *out, *err;
	struct stat st;

	/* Read MK4B manifest dynamically from build/mkd.bundle. */
	pkg = (unsigned char *)test_read_alloc(bundle_path, &bsz);
	CHECK(bsz >= MK4B_HDR && !memcmp(pkg, "MK4B", 4) &&
	      MK4B_G32(pkg + 4) == MK4B_VER);
	raw_len = (size_t)MK4B_G64(pkg + 40);
	count = MK4B_G32(pkg + 48);
	CHECK(raw_len > 0 && raw_len <= MK4B_MAX && count >= 20);

	lib = dlopen("/usr/lib/libcompression.dylib", RTLD_LAZY);
	CHECK(lib != NULL);
	*(void **)(&dec_fn) = dlsym(lib, "compression_decode_buffer");
	CHECK(dec_fn != NULL);
	raw = emalloc(raw_len + 1);
	dec_len = dec_fn(raw, raw_len + 1, pkg + MK4B_HDR, bsz - MK4B_HDR,
	                 NULL, COMPRESSION_LZFSE);
	CHECK(dec_len == raw_len);
	free(pkg);
	dlclose(lib);

	/* Verify every MK4B entry exists with matching size & mode. */
	for (idx = 0; idx < count; idx++) {
		uint16_t pl;
		uint32_t mode, want_mode;
		uint64_t ds;

		CHECK(off + MK4B_ENT <= raw_len);
		pl = MK4B_G16(raw + off);
		mode = MK4B_G32(raw + off + 2) & 0777u;
		ds = MK4B_G64(raw + off + 6);
		off += MK4B_ENT;
		CHECK(pl > 0 && pl <= raw_len - off &&
		      ds <= raw_len - off - pl &&
		      mk4b_relpath_ok((const char *)(raw + off), pl));
		CHECK(snprintf(path, sizeof(path), "%s/%.*s", runtime_dir,
		               (int)pl,
		               (const char *)(raw + off)) < (int)sizeof(path));
		CHECK(lstat(path, &st) == 0 && S_ISREG(st.st_mode));
		CHECK((uint64_t)st.st_size == ds);
		want_mode = mode ? mode : 0644u;
		CHECK((st.st_mode & 0777u) == want_mode);
		off += pl + ds;
	}
	CHECK(off == raw_len);
	free(raw);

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
	char tmp[PATH_MAX], bin[PATH_MAX], home[PATH_MAX], bundle[PATH_MAX];
	char tmp_dir[PATH_MAX], work[PATH_MAX], cache[PATH_MAX];
	char rname[64], rdir[PATH_MAX], rname2[64], rdir2[PATH_MAX];
	char ready[PATH_MAX];
	struct stat ready_before, ready_after;
	char *out, *err;
	int rc;

	if (argc < 2) {
		fprintf(stderr, "usage: %s MKD_BIN\n", argv[0]);
		return 2;
	}
	CHECK(access(argv[1], X_OK) == 0);
	snprintf(bundle, sizeof(bundle), "%s", argv[1]);
	CHECK(mkd_parent_dir(bundle));
	CHECK(snprintf(bundle + strlen(bundle),
	               sizeof(bundle) - strlen(bundle), "/mkd.bundle") <
	      (int)(sizeof(bundle) - strlen(bundle)));
	CHECK(test_is_file(bundle));

	test_mkdtemp(tmp, sizeof(tmp), "mkd-standalone");
	CHECK(snprintf(bin, sizeof(bin), "%s/bin/mkd", tmp) <
	      (int)sizeof(bin));
	CHECK(snprintf(home, sizeof(home), "%s/home", tmp) <
	      (int)sizeof(home));
	CHECK(snprintf(tmp_dir, sizeof(tmp_dir), "%s/tmp", tmp) <
	      (int)sizeof(tmp_dir));
	CHECK(snprintf(work, sizeof(work), "%s/work", tmp) <
	      (int)sizeof(work));
	mkdir_p(home);
	mkdir_p(tmp_dir);
	mkdir_p(work);
	{
		char *bindir = pathf("%s/bin", tmp);

		mkdir_p(bindir);
		free(bindir);
	}
	CHECK(mkd_copy_file(argv[1], bin, 0755) == 0);

	/* 1. Initial invocation extracts embedded bundle and prunes stale
	 * sibling runtime-*. */
	CHECK(snprintf(cache, sizeof(cache), "%s/Library/Caches/makde", home) <
	      (int)sizeof(cache));
	test_write_textf(cache, "runtime-0000000000000000/stale.txt",
	                 "stale\n");
	rc = run_isolated(bin, home, tmp_dir, work,
	                  (char *[]){ "./makde", "-h", NULL }, &out, &err);
	CHECK(rc == 0 && !*err && strstr(out, "usage: mkd "));
	free(out);
	free(err);

	CHECK(test_absentf(cache, "runtime-0000000000000000"));
	find_single_runtime(cache, rname, sizeof(rname), rdir, sizeof(rdir));
	CHECK(snprintf(ready, sizeof(ready), "%s/.ready", rdir) <
	      (int)sizeof(ready));
	CHECK(lstat(ready, &ready_before) == 0 &&
	      S_ISREG(ready_before.st_mode));
	verify_extracted_against_bundle(bundle, rdir, home, tmp_dir, work);

	/* 2. Subsequent invocation reuses cached runtime without
	 * re-extracting. */
	rc = run_isolated(bin, home, tmp_dir, work,
	                  (char *[]){ "./makde", "-h", NULL }, &out, &err);
	CHECK(rc == 0 && !*err && strstr(out, "usage: mkd "));
	free(out);
	free(err);
	find_single_runtime(cache, rname2, sizeof(rname2), rdir2,
	                    sizeof(rdir2));
	CHECK(!strcmp(rdir, rdir2) && !strcmp(rname, rname2));
	CHECK(lstat(ready, &ready_after) == 0);
	CHECK(ready_before.st_ino == ready_after.st_ino &&
	      ready_before.st_mtimespec.tv_sec ==
	              ready_after.st_mtimespec.tv_sec &&
	      ready_before.st_mtimespec.tv_nsec ==
	              ready_after.st_mtimespec.tv_nsec);

	CHECK(chdir("/") == 0);
	mkd_remove_tree(tmp, 1);
	puts("PASS: standalone mkd binary self-extracts, matches MK4B "
	     "manifest,"
	     " prunes stale cache, validates signatures and reuses cache");
	return 0;
}
