#define main install_main_orig
#include "../src/install.c"
#undef main

#define CHECK(e) do { \
	if (!(e)) { \
		fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #e); \
		exit(1); \
	} \
} while (0)

static void
put_file(const char *path, const char *content)
{
	char *copy = pathf("%s", path);
	char *slash = strrchr(copy, '/');

	if (slash && slash != copy) {
		*slash = '\0';
		mkdir_p(copy);
	}
	free(copy);
	write_file(path, content);
}

static void
silence(int fd)
{
	int devnull = open("/dev/null", O_WRONLY);

	CHECK(devnull >= 0);
	CHECK(dup2(devnull, fd) >= 0);
	close(devnull);
}

static int
run_child(int (*func)(void *), void *arg)
{
	pid_t pid;
	int status;

	pid = fork();
	CHECK(pid >= 0);
	if (!pid) {
		silence(STDERR_FILENO);
		_exit(func(arg));
	}
	while (waitpid(pid, &status, 0) < 0) {
		if (errno != EINTR)
			die("waitpid:");
	}
	if (WIFEXITED(status))
		return WEXITSTATUS(status);
	return 128 + WTERMSIG(status);
}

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

static void
sync_replacement(const char *tool)
{
	char directory[] = "/private/tmp/mak4-sync.XXXXXX", old[4] = {0};
	char *source, *target, *destination;
	struct stat before, after;
	struct timespec times[2] = {{12345678, 0}, {12345678, 0}};
	int held;

	CHECK(mkdtemp(directory));
	source = pathf("%s/source", directory);
	destination = pathf("%s/target", directory);
	target = pathf("%s/target/source", directory);
	put_file(source, "new");
	put_file(target, "old");
	CHECK(chmod(source, 0751) == 0);
	CHECK(utimensat(AT_FDCWD, source, times, 0) == 0);
	CHECK(stat(target, &before) == 0);
	held = open(target, O_RDONLY);
	CHECK(held >= 0);
	CHECK(run((char *[]){(char *)tool, "into",
	    destination, source, NULL}, NULL, -1) == 0);
	CHECK(read(held, old, 3) == 3 && !strcmp(old, "old"));
	CHECK(close(held) == 0 && stat(target, &after) == 0);
	CHECK(before.st_ino != after.st_ino);
	CHECK((after.st_mode & 07777) == 0751 && after.st_mtime == 12345678);
	held = open(target, O_RDONLY);
	CHECK(held >= 0);
	CHECK(read(held, old, 3) == 3 && !strcmp(old, "new"));
	CHECK(close(held) == 0);
	free(source);
	free(target);
	free(destination);
	remove_tree(directory);
}

int
main(int argc, char **argv)
{
	char root_tmp[] = "/private/tmp/mak4-inst-root.XXXXXX";
	char dest_tmp[] = "/private/tmp/mak4-inst-dest.XXXXXX";
	char *path, *text, *tree_sub;
	char *sync_path, *hash_path;
	char link_target[PATH_MAX];
	ssize_t link_len;
	struct test_args ta;
	int rc;

	if (argc < 3) {
		fprintf(stderr, "usage: %s SYNC HASH\n", argv[0]);
		return 1;
	}
	sync_path = argv[1];
	hash_path = argv[2];
	CHECK(access(sync_path, X_OK) == 0);
	CHECK(access(hash_path, X_OK) == 0);
	sync_replacement(sync_path);
	CHECK(setenv("MAK4_SYNC", sync_path, 1) == 0);
	CHECK(setenv("MAK4_HASH", hash_path, 1) == 0);

	CHECK(mkdtemp(root_tmp));
	CHECK(mkdtemp(dest_tmp));
	CHECK(setenv("MAK4_ROOT", root_tmp, 1) == 0);

	/* Prefix validation errors */
	ta.argc = 2;
	ta.argv = (char *[]){"install", "", NULL};
	rc = run_child(call_install, &ta);
	CHECK(rc != 0);

	ta.argv = (char *[]){"install", "relative/prefix", NULL};
	rc = run_child(call_install, &ta);
	CHECK(rc != 0);

	ta.argv = (char *[]){"install", "/", NULL};
	rc = run_child(call_install, &ta);
	CHECK(rc != 0);

	ta.argv = (char *[]){"install", "/has/\n/newline", NULL};
	rc = run_child(call_install, &ta);
	CHECK(rc != 0);

	/* Destination matches root error: root is <base>/libexec/mak4 */
	tree_sub = pathf("%s/libexec/mak4", root_tmp);
	mkdir_p(tree_sub);
	CHECK(setenv("MAK4_ROOT", tree_sub, 1) == 0);
	ta.argc = 3;
	ta.argv = (char *[]){"install", root_tmp, "", NULL};
	rc = run_child(call_install, &ta);
	CHECK(rc != 0);
	free(tree_sub);
	CHECK(setenv("MAK4_ROOT", root_tmp, 1) == 0);

	/* Populate required directories in root */
	path = pathf("%s/src/root.c", root_tmp);
	put_file(path, "int main(void) { return 0; }\n");
	free(path);
	path = pathf("%s/src/status-owners", root_tmp);
	put_file(path, "status-owners\n");
	free(path);
	path = pathf("%s/src/runtime", root_tmp);
	put_file(path, "runtime\n");
	free(path);

	path = pathf("%s/config/panel.json", root_tmp);
	put_file(path, "{}\n");
	free(path);
	path = pathf("%s/themes/oxygen.tsv", root_tmp);
	put_file(path, "theme\n");
	free(path);
	path = pathf("%s/profiles/default", root_tmp);
	put_file(path, "profile\n");
	free(path);

	path = pathf("%s/assets/logo.png", root_tmp);
	put_file(path, "logo\n");
	free(path);
	path = pathf("%s/assets/sources/src.svg", root_tmp);
	put_file(path, "svg\n");
	free(path);
	path = pathf("%s/assets/build-icons.sh", root_tmp);
	put_file(path, "build-oxygen\n");
	free(path);
	path = pathf("%s/assets/build-tray.sh", root_tmp);
	put_file(path, "build-tray\n");
	free(path);
	path = pathf("%s/assets/.DS_Store", root_tmp);
	put_file(path, "ds_store\n");
	free(path);

	path = pathf("%s/man/man7/mak4-dock.7", root_tmp);
	put_file(path, ".TH MAK4-DOCK 7\n");
	free(path);
	path = pathf("%s/man/man1/mak4.1", root_tmp);
	put_file(path, ".TH MAK4 1\n");
	free(path);

	/* Missing manifest error: trees exist but no .production-manifest */
	ta.argc = 3;
	ta.argv = (char *[]){"install", "/usr/local", dest_tmp, NULL};
	rc = run_child(call_install, &ta);
	CHECK(rc != 0);

	/* Add manifest and binaries */
	path = pathf("%s/build/.production-manifest", root_tmp);
	put_file(path, "build/mak4\nbuild/mak4-root\n"
	    "build/core-a\nbuild/core-b\n");
	free(path);
	path = pathf("%s/build/mak4-root", root_tmp);
	put_file(path, "binary-root\n");
	free(path);

	path = pathf("%s/build/mak4", root_tmp);
	put_file(path, "binary-mak4\n");
	free(path);
	path = pathf("%s/build/core-a", root_tmp);
	put_file(path, "binary-core-a\n");
	free(path);
	path = pathf("%s/build/core-b", root_tmp);
	put_file(path, "binary-core-b\n");
	free(path);
	path = pathf("%s/build/stale-tool", root_tmp);
	put_file(path, "binary-stale\n");
	free(path);

	/* Successful install into custom destdir */
	ta.argc = 3;
	ta.argv = (char *[]){"install", "/opt/mak4", dest_tmp, NULL};
	rc = run_child(call_install, &ta);
	CHECK(rc == 0);

	/* Check synced trees */
	path = pathf("%s/opt/mak4/libexec/mak4/build/mak4-root", dest_tmp);
	CHECK(is_file(path));
	free(path);
	path = pathf("%s/opt/mak4/libexec/mak4/config/panel.json", dest_tmp);
	CHECK(is_file(path));
	free(path);
	path = pathf("%s/opt/mak4/libexec/mak4/themes/oxygen.tsv", dest_tmp);
	CHECK(is_file(path));
	free(path);
	path = pathf("%s/opt/mak4/libexec/mak4/profiles/default", dest_tmp);
	CHECK(is_file(path));
	free(path);
	path = pathf("%s/opt/mak4/libexec/mak4/assets/logo.png", dest_tmp);
	CHECK(is_file(path));
	free(path);

	/* Check pruned asset files */
	path = pathf("%s/opt/mak4/libexec/mak4/assets/sources", dest_tmp);
	CHECK(access(path, F_OK) < 0);
	free(path);
	path = pathf("%s/opt/mak4/libexec/mak4/assets/build-icons.sh", dest_tmp);
	CHECK(access(path, F_OK) < 0);
	free(path);
	path = pathf("%s/opt/mak4/libexec/mak4/assets/build-tray.sh", dest_tmp);
	CHECK(access(path, F_OK) < 0);
	free(path);
	path = pathf("%s/opt/mak4/libexec/mak4/assets/.DS_Store", dest_tmp);
	CHECK(access(path, F_OK) < 0);
	free(path);

	/* Check manifest binaries copied */
	path = pathf("%s/opt/mak4/libexec/mak4/build/mak4", dest_tmp);
	CHECK(is_file(path));
	free(path);
	path = pathf("%s/opt/mak4/libexec/mak4/build/core-a", dest_tmp);
	CHECK(is_file(path));
	free(path);
	path = pathf("%s/opt/mak4/libexec/mak4/build/core-b", dest_tmp);
	CHECK(is_file(path));
	free(path);
	path = pathf("%s/opt/mak4/libexec/mak4/build/stale-tool", dest_tmp);
	CHECK(access(path, F_OK) < 0);
	free(path);

	/* Check standalone files */
	path = pathf("%s/opt/mak4/libexec/mak4/mak4", dest_tmp);
	CHECK(is_file(path));
	free(path);
	path = pathf("%s/opt/mak4/share/man/man7/mak4-dock.7", dest_tmp);
	CHECK(is_file(path));
	free(path);

	/* Check markers and receipt */
	path = pathf("%s/opt/mak4/libexec/mak4/.source-root", dest_tmp);
	CHECK(is_file(path));
	free(path);
	path = pathf("%s/opt/mak4/libexec/mak4/.installed", dest_tmp);
	CHECK(is_file(path));
	free(path);
	path = pathf("%s/opt/mak4/libexec/mak4/.build-receipt", dest_tmp);
	CHECK(is_file(path));
	free(path);

	/* Check bin symlink and man page */
	path = pathf("%s/opt/mak4/bin/mak4", dest_tmp);
	link_len = readlink(path, link_target, sizeof(link_target) - 1);
	CHECK(link_len > 0);
	link_target[link_len] = '\0';
	CHECK(!strcmp(link_target, "../libexec/mak4/mak4"));
	free(path);

	path = pathf("%s/opt/mak4/share/man/man1/mak4.1", dest_tmp);
	CHECK(is_file(path));
	free(path);

	/* Test update and pruning of unexpected binary */
	path = pathf("%s/opt/mak4/libexec/mak4/build/obsolete-tool", dest_tmp);
	put_file(path, "obsolete\n");
	CHECK(is_file(path));
	free(path);

	rc = run_child(call_install, &ta);
	CHECK(rc == 0);
	path = pathf("%s/opt/mak4/libexec/mak4/build/obsolete-tool", dest_tmp);
	CHECK(access(path, F_OK) < 0);
	free(path);

	/* Test without destdir sets .install-prefix in root/build */
	ta.argc = 2;
	ta.argv = (char *[]){"install", dest_tmp, NULL};
	rc = run_child(call_install, &ta);
	CHECK(rc == 0);
	path = pathf("%s/build/.install-prefix", root_tmp);
	CHECK(is_file(path));
	{
		FILE *f = fopen(path, "r");
		char line[128] = {0};

		CHECK(f);
		text = fgets(line, sizeof(line), f);
		CHECK(text);
		fclose(f);
		CHECK(strstr(line, dest_tmp));
	}
	free(path);

	/* Test vendor/ -> XDG/MAK4_DATA_DIR non-destructive KDE theme install + DESTDIR isolation */
	{
		char data_tmp[] = "/private/tmp/mak4-inst-data.XXXXXX";
		char buf[128] = {0};
		FILE *f;

		CHECK(mkdtemp(data_tmp));
		path = pathf("%s/vendor/oxygen/desktoptheme/oxygen/colors", root_tmp);
		put_file(path, "oxygen-colors\n");
		free(path);
		path = pathf("%s/vendor/oxygen/color-schemes/Oxygen.colors", root_tmp);
		put_file(path, "scheme-oxygen\n");
		free(path);
		path = pathf("%s/vendor/oxygen/lookandfeel/org.kde.oxygen/contents/defaults", root_tmp);
		put_file(path, "[plasmarc][Theme]\nname=oxygen\n");
		free(path);
		path = pathf("%s/vendor/oxygen-icons/index.theme", root_tmp);
		put_file(path, "[Icon Theme]\nName=Oxygen\n");
		free(path);
		path = pathf("%s/vendor/libplasma/src/desktoptheme/breeze/plasmarc", root_tmp);
		put_file(path, "[BlurBehindEffect]\nenabled=true\n");
		free(path);

		/* Pre-existing user theme + user override in oxygen must be preserved */
		path = pathf("%s/plasma/desktoptheme/breeze-dark/colors", data_tmp);
		put_file(path, "user-breeze-dark\n");
		free(path);
		path = pathf("%s/plasma/desktoptheme/oxygen/colors", data_tmp);
		put_file(path, "user-customized-oxygen\n");
		free(path);

		/* 1) DESTDIR without MAK4_DATA_DIR stages under DESTDIR and leaves data_tmp & $HOME untouched */
		unsetenv("MAK4_DATA_DIR");
		ta.argc = 3;
		ta.argv = (char *[]){"install", "/opt/mak4", dest_tmp, NULL};
		rc = run_child(call_install, &ta);
		CHECK(rc == 0);
		path = pathf("%s/opt/mak4/share/mak4/plasma/desktoptheme/oxygen/colors", dest_tmp);
		CHECK(is_file(path));
		free(path);
		path = pathf("%s/color-schemes/Oxygen.colors", data_tmp);
		CHECK(access(path, F_OK) < 0);
		free(path);

		/* 2) MAK4_DATA_DIR set populates defaults non-destructively */
		CHECK(setenv("MAK4_DATA_DIR", data_tmp, 1) == 0);
		ta.argc = 2;
		ta.argv = (char *[]){"install", dest_tmp, NULL};
		rc = run_child(call_install, &ta);
		CHECK(rc == 0);
		path = pathf("%s/color-schemes/Oxygen.colors", data_tmp);
		CHECK(is_file(path));
		free(path);
		path = pathf("%s/icons/oxygen/index.theme", data_tmp);
		CHECK(is_file(path));
		free(path);
		path = pathf("%s/plasma/look-and-feel/org.kde.oxygen/contents/defaults", data_tmp);
		CHECK(is_file(path));
		free(path);
		path = pathf("%s/plasma/desktoptheme/breeze/plasmarc", data_tmp);
		CHECK(is_file(path));
		free(path);
		path = pathf("%s/plasma/desktoptheme/breeze-dark/colors", data_tmp);
		CHECK(is_file(path));
		free(path);
		path = pathf("%s/plasma/desktoptheme/oxygen/colors", data_tmp);
		f = fopen(path, "r");
		CHECK(f && fgets(buf, sizeof(buf), f));
		fclose(f);
		CHECK(strcmp(buf, "user-customized-oxygen\n") == 0);
		free(path);
		unsetenv("MAK4_DATA_DIR");
		remove_tree(data_tmp);
	}

	remove_tree(root_tmp);
	remove_tree(dest_tmp);
	puts("PASS: mak4 install tree synchronization, manifest pruning and receipts");
	return 0;
}
