#include "helpers.h"
#define main install_main_orig
#include "../src/install.c"
#undef main

struct test_args {
	int argc;
	char **argv;
};

static int
test_run_fn(int (*fn)(void *), void *ctx, int quiet_stderr)
{
	pid_t pid = fork();
	CHECK(pid >= 0);
	if (!pid) {
		if (quiet_stderr) {
			int dn = open("/dev/null", O_WRONLY);
			CHECK(dn >= 0 && dup2(dn, STDERR_FILENO) >= 0);
			close(dn);
		}
		_exit(fn(ctx));
	}
	return test_wait_pid(pid);
}

static int
call_install(void *arg)
{
	struct test_args *ta = arg;

	return install_main(ta->argc, ta->argv);
}

int
main(void)
{
	char root_tmp[PATH_MAX], dest_tmp[PATH_MAX], noman_tmp[PATH_MAX];
	char buf[1024];
	char *path, *tree_sub;
	const char *bad_prefixes[] = { "", "relative/prefix", "/",
	                               "/has/\n/newline" };
	struct stat st, before, after;
	struct test_args ta;
	size_t i;
	int held;

	test_mkdtemp(root_tmp, sizeof(root_tmp), "mkd-inst-root");
	test_mkdtemp(dest_tmp, sizeof(dest_tmp), "mkd-inst-dest");
	CHECK(setenv("MKD_ROOT", root_tmp, 1) == 0);

	/* Reject invalid PREFIX values and extra CLI arguments. */
	ta.argc = 2;
	for (i = 0; i < LEN(bad_prefixes); i++) {
		ta.argv =
			(char *[]){ "install", (char *)bad_prefixes[i], NULL };
		CHECK(test_run_fn(call_install, &ta, 1) == 2);
	}
	ta.argc = 4;
	ta.argv =
		(char *[]){ "install", "/opt/makde", dest_tmp, "extra", NULL };
	CHECK(test_run_fn(call_install, &ta, 1) == 2);

	/* Reject installing over the source checkout. */
	tree_sub = pathf("%s/libexec/makde", root_tmp);
	mkdir_p(tree_sub);
	CHECK(setenv("MKD_ROOT", tree_sub, 1) == 0);
	ta.argc = 3;
	ta.argv = (char *[]){ "install", root_tmp, "", NULL };
	CHECK(test_run_fn(call_install, &ta, 1) == 1);
	free(tree_sub);
	CHECK(setenv("MKD_ROOT", root_tmp, 1) == 0);

	/* Reject missing build/mkd binary. */
	test_write_textf(root_tmp, "build/man/man1/mkd.1", ".TH MKD 1\n");
	test_write_textf(root_tmp, "build/man/man3/mkd-code-page.3",
	                 ".TH CODE-PAGE 3\n");
	test_write_textf(root_tmp, "build/man/man7/mkd-dock.7",
	                 ".TH MKD-DOCK 7\n");
	test_write_textf(root_tmp, "build/man/man8/mkd-tests.8",
	                 ".TH TESTS 8\n");
	ta.argc = 3;
	ta.argv = (char *[]){ "install", "/opt/makde", dest_tmp, NULL };
	CHECK(test_run_fn(call_install, &ta, 1) == 1);

	/* Fresh single-binary install into custom DESTDIR. */
	path = pathf("%s/build/mkd", root_tmp);
	test_write_exec(path, "standalone-mkd-v1\n");
	free(path);
	CHECK(test_run_fn(call_install, &ta, 1) == 0);

	path = pathf("%s/opt/makde/bin/mkd", dest_tmp);
	CHECK(lstat(path, &st) == 0 && S_ISREG(st.st_mode));
	CHECK((st.st_mode & 07777) == 0755);
	test_read_buf(path, buf, sizeof(buf));
	CHECK(!strcmp(buf, "standalone-mkd-v1\n"));
	free(path);

	CHECK(test_is_filef(dest_tmp, "opt/makde/share/man/man1/mkd.1"));
	CHECK(test_is_filef(dest_tmp, "opt/makde/share/man/man7/mkd-dock.7"));
	CHECK(test_absentf(dest_tmp,
	                   "opt/makde/share/man/man3/mkd-code-page.3"));
	CHECK(test_absentf(dest_tmp, "opt/makde/share/man/man8/mkd-tests.8"));
	CHECK(test_absentf(dest_tmp, "opt/makde/libexec/makde"));
	CHECK(test_absentf(dest_tmp, "opt/makde/share/makde"));

	/* Upgrade removes legacy libexec/makde and replaces bin symlink. */
	test_write_textf(dest_tmp, "opt/makde/libexec/makde/makde", "old\n");
	test_write_textf(dest_tmp, "opt/makde/libexec/makde/.source-root",
	                 "/old/src\n");
	test_write_textf(dest_tmp, "opt/makde/libexec/makde/.installed",
	                 "/opt/mkd\n");
	test_write_textf(dest_tmp, "opt/makde/libexec/makde/.build-receipt",
	                 "abc\n");
	path = pathf("%s/opt/makde/bin/mkd", dest_tmp);
	CHECK(unlink(path) == 0);
	CHECK(symlink("../libexec/makde/makde", path) == 0);
	CHECK(test_run_fn(call_install, &ta, 1) == 0);
	CHECK(lstat(path, &before) == 0 && S_ISREG(before.st_mode));
	CHECK((before.st_mode & 07777) == 0755);
	CHECK(test_absentf(dest_tmp, "opt/makde/libexec/makde"));

	/* Atomic overwrite preserves open descriptor to old binary. */
	held = open(path, O_RDONLY);
	CHECK(held >= 0);
	{
		char *src = pathf("%s/build/mkd", root_tmp);

		test_write_exec(src, "standalone-mkd-v2\n");
		free(src);
	}
	CHECK(test_run_fn(call_install, &ta, 1) == 0);
	memset(buf, 0, sizeof(buf));
	CHECK(read(held, buf, sizeof(buf) - 1) > 0);
	CHECK(!strcmp(buf, "standalone-mkd-v1\n"));
	CHECK(close(held) == 0);
	CHECK(lstat(path, &after) == 0 && S_ISREG(after.st_mode));
	CHECK(before.st_ino != after.st_ino);
	CHECK((after.st_mode & 07777) == 0755);
	test_read_buf(path, buf, sizeof(buf));
	CHECK(!strcmp(buf, "standalone-mkd-v2\n"));
	free(path);

	/* Empty DESTDIR removes legacy libexec tree and writes
	 * build/.install-prefix. */
	test_write_textf(dest_tmp, "libexec/makde/stale", "old\n");
	ta.argc = 2;
	ta.argv = (char *[]){ "install", dest_tmp, NULL };
	CHECK(test_run_fn(call_install, &ta, 1) == 0);
	CHECK(test_absentf(dest_tmp, "libexec/makde"));
	path = pathf("%s/build/.install-prefix", root_tmp);
	CHECK(test_is_file(path));
	test_read_buf(path, buf, sizeof(buf));
	CHECK(strstr(buf, dest_tmp) != NULL);
	free(path);

	/* Install without generated build/man/ directory succeeds and creates
	 * no share/man. */
	path = pathf("%s/build/man", root_tmp);
	mkd_remove_tree(path, 1);
	free(path);
	test_mkdtemp(noman_tmp, sizeof(noman_tmp), "mkd-inst-noman");
	ta.argc = 3;
	ta.argv = (char *[]){ "install", "/opt/makde", noman_tmp, NULL };
	CHECK(test_run_fn(call_install, &ta, 1) == 0);
	CHECK(test_is_filef(noman_tmp, "opt/makde/bin/mkd"));
	CHECK(test_absentf(noman_tmp, "opt/makde/share/man"));
	mkd_remove_tree(noman_tmp, 1);

	mkd_remove_tree(root_tmp, 1);
	mkd_remove_tree(dest_tmp, 1);
	puts("PASS: single-binary installation, atomic overwrite and legacy "
	     "cleanup");
	return 0;
}
