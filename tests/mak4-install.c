#include "helpers.h"
#define main install_main_orig
#include "../src/install.c"
#undef main

struct test_args {
	int argc;
	char **argv;
};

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

	test_mkdtemp(root_tmp, sizeof(root_tmp), "mak4-inst-root");
	test_mkdtemp(dest_tmp, sizeof(dest_tmp), "mak4-inst-dest");
	CHECK(setenv("MAK4_ROOT", root_tmp, 1) == 0);

	/* Reject invalid PREFIX values. */
	ta.argc = 2;
	for (i = 0; i < LEN(bad_prefixes); i++) {
		ta.argv =
			(char *[]){ "install", (char *)bad_prefixes[i], NULL };
		CHECK(test_run_fn(call_install, &ta, 1) != 0);
	}

	/* Reject installing over the source checkout. */
	tree_sub = pathf("%s/libexec/mak4", root_tmp);
	mkdir_p(tree_sub);
	CHECK(setenv("MAK4_ROOT", tree_sub, 1) == 0);
	ta.argc = 3;
	ta.argv = (char *[]){ "install", root_tmp, "", NULL };
	CHECK(test_run_fn(call_install, &ta, 1) != 0);
	free(tree_sub);
	CHECK(setenv("MAK4_ROOT", root_tmp, 1) == 0);

	/* Reject missing build/mak4 binary. */
	test_write_textf(root_tmp, "build/man/man1/mak4.1", ".TH MAK4 1\n");
	test_write_textf(root_tmp, "build/man/man3/mak4-code-page.3",
	                 ".TH CODE-PAGE 3\n");
	test_write_textf(root_tmp, "build/man/man7/mak4-dock.7",
	                 ".TH MAK4-DOCK 7\n");
	test_write_textf(root_tmp, "build/man/man8/mak4-tests.8",
	                 ".TH TESTS 8\n");
	ta.argc = 3;
	ta.argv = (char *[]){ "install", "/opt/mak4", dest_tmp, NULL };
	CHECK(test_run_fn(call_install, &ta, 1) != 0);

	/* Fresh single-binary install into custom DESTDIR. */
	path = pathf("%s/build/mak4", root_tmp);
	test_write_exec(path, "standalone-mak4-v1\n");
	free(path);
	CHECK(test_run_fn(call_install, &ta, 1) == 0);

	path = pathf("%s/opt/mak4/bin/mak4", dest_tmp);
	CHECK(lstat(path, &st) == 0 && S_ISREG(st.st_mode));
	CHECK((st.st_mode & 07777) == 0755);
	test_read_buf(path, buf, sizeof(buf));
	CHECK(!strcmp(buf, "standalone-mak4-v1\n"));
	free(path);

	CHECK(test_is_filef(dest_tmp, "opt/mak4/share/man/man1/mak4.1"));
	CHECK(test_is_filef(dest_tmp, "opt/mak4/share/man/man7/mak4-dock.7"));
	CHECK(test_absentf(dest_tmp,
	                   "opt/mak4/share/man/man3/mak4-code-page.3"));
	CHECK(test_absentf(dest_tmp, "opt/mak4/share/man/man8/mak4-tests.8"));
	CHECK(test_absentf(dest_tmp, "opt/mak4/libexec/mak4"));
	CHECK(test_absentf(dest_tmp, "opt/mak4/share/mak4"));

	/* Upgrade removes legacy libexec/mak4 and replaces bin symlink. */
	test_write_textf(dest_tmp, "opt/mak4/libexec/mak4/mak4", "old\n");
	test_write_textf(dest_tmp, "opt/mak4/libexec/mak4/.source-root",
	                 "/old/src\n");
	test_write_textf(dest_tmp, "opt/mak4/libexec/mak4/.installed",
	                 "/opt/mak4\n");
	test_write_textf(dest_tmp, "opt/mak4/libexec/mak4/.build-receipt",
	                 "abc\n");
	path = pathf("%s/opt/mak4/bin/mak4", dest_tmp);
	CHECK(unlink(path) == 0);
	CHECK(symlink("../libexec/mak4/mak4", path) == 0);
	CHECK(test_run_fn(call_install, &ta, 1) == 0);
	CHECK(lstat(path, &before) == 0 && S_ISREG(before.st_mode));
	CHECK((before.st_mode & 07777) == 0755);
	CHECK(test_absentf(dest_tmp, "opt/mak4/libexec/mak4"));

	/* Atomic overwrite preserves open descriptor to old binary. */
	held = open(path, O_RDONLY);
	CHECK(held >= 0);
	{
		char *src = pathf("%s/build/mak4", root_tmp);

		test_write_exec(src, "standalone-mak4-v2\n");
		free(src);
	}
	CHECK(test_run_fn(call_install, &ta, 1) == 0);
	memset(buf, 0, sizeof(buf));
	CHECK(read(held, buf, sizeof(buf) - 1) > 0);
	CHECK(!strcmp(buf, "standalone-mak4-v1\n"));
	CHECK(close(held) == 0);
	CHECK(lstat(path, &after) == 0 && S_ISREG(after.st_mode));
	CHECK(before.st_ino != after.st_ino);
	CHECK((after.st_mode & 07777) == 0755);
	test_read_buf(path, buf, sizeof(buf));
	CHECK(!strcmp(buf, "standalone-mak4-v2\n"));
	free(path);

	/* Empty DESTDIR removes legacy libexec tree and writes
	 * build/.install-prefix. */
	test_write_textf(dest_tmp, "libexec/mak4/stale", "old\n");
	ta.argc = 2;
	ta.argv = (char *[]){ "install", dest_tmp, NULL };
	CHECK(test_run_fn(call_install, &ta, 1) == 0);
	CHECK(test_absentf(dest_tmp, "libexec/mak4"));
	path = pathf("%s/build/.install-prefix", root_tmp);
	CHECK(test_is_file(path));
	test_read_buf(path, buf, sizeof(buf));
	CHECK(strstr(buf, dest_tmp) != NULL);
	free(path);

	/* Install without generated build/man/ directory succeeds and creates
	 * no share/man. */
	path = pathf("%s/build/man", root_tmp);
	mak4_remove_tree(path, 1);
	free(path);
	test_mkdtemp(noman_tmp, sizeof(noman_tmp), "mak4-inst-noman");
	ta.argc = 3;
	ta.argv = (char *[]){ "install", "/opt/mak4", noman_tmp, NULL };
	CHECK(test_run_fn(call_install, &ta, 1) == 0);
	CHECK(test_is_filef(noman_tmp, "opt/mak4/bin/mak4"));
	CHECK(test_absentf(noman_tmp, "opt/mak4/share/man"));
	mak4_remove_tree(noman_tmp, 1);

	mak4_remove_tree(root_tmp, 1);
	mak4_remove_tree(dest_tmp, 1);
	puts("PASS: single-binary installation, atomic overwrite and legacy "
	     "cleanup");
	return 0;
}
