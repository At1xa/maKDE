/* Install standalone mak4 binary and manuals; remove legacy libexec tree. */
#define _DARWIN_C_SOURCE

#include <dirent.h>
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

#include "asset-path.h"
#include "util.h"

#define LEN(a) (sizeof(a) / sizeof(*(a)))

char *argv0 = "install";

static int
is_file(const char *path)
{
	struct stat st;

	return stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

static void
write_line_file(const char *dir, const char *name, const char *val)
{
	char path[PATH_MAX], text[PATH_MAX];

	if (snprintf(path, sizeof(path), "%s/%s", dir, name) >=
	            (int)sizeof(path) ||
	    snprintf(text, sizeof(text), "%s\n", val) >= (int)sizeof(text))
		die("path too long: %s/%s", dir, name);
	if (mak4_write_text(path, text) < 0)
		die("%s:", path);
}

static void
install_manuals(const char *root, const char *base)
{
	static const int sections[] = { 1, 7 };
	struct dirent *entry;
	struct stat st;
	char dir[PATH_MAX], source[PATH_MAX], target[PATH_MAX], dst[PATH_MAX];
	DIR *d;
	size_t i;

	for (i = 0; i < LEN(sections); i++) {
		snprintf(dir, sizeof(dir), "%s/man/man%d", root, sections[i]);
		if (!(d = opendir(dir)))
			continue;
		snprintf(target, sizeof(target), "%s/share/man/man%d", base,
		         sections[i]);
		mkdir_p(target);
		while ((entry = readdir(d))) {
			if (entry->d_name[0] == '.')
				continue;
			if (snprintf(source, sizeof(source), "%s/%s", dir,
			             entry->d_name) >= (int)sizeof(source) ||
			    snprintf(dst, sizeof(dst), "%s/%s", target,
			             entry->d_name) >= (int)sizeof(dst))
				die("manual path too long: %s", entry->d_name);
			if (stat(source, &st) == 0 && S_ISREG(st.st_mode) &&
			    mak4_copy_file(source, dst, 0644) < 0)
				die("copy %s to %s:", source, dst);
		}
		closedir(d);
	}
}

static void
strip_component(char *path)
{
	char *slash = strrchr(path, '/');

	if (slash)
		slash[slash == path ? 1 : 0] = '\0';
}

static char *
root_from_argv0(const char *arg)
{
	char cwd[PATH_MAX], full[PATH_MAX], probe[PATH_MAX],
		resolved[PATH_MAX];
	const char *env;

	if (!getcwd(cwd, sizeof(cwd)))
		die("getcwd:");
	if (strchr(arg, '/')) {
		snprintf(full, sizeof(full), "%s%s%s",
		         arg[0] == '/' ? "" : cwd, arg[0] == '/' ? "" : "/",
		         arg);
		strip_component(full);
		strip_component(full);
		if (realpath(full, resolved) &&
		    snprintf(probe, sizeof(probe), "%s/Makefile", resolved) >
		            0 &&
		    is_file(probe))
			return copy_string(resolved);
	}
	if ((env = getenv("MAK4_ROOT")) && *env && realpath(env, resolved))
		return copy_string(resolved);
	if (is_file("build/mak4") && realpath(cwd, resolved))
		return copy_string(resolved);
	return copy_string(cwd);
}

static void
copy_tree(const char *src, const char *dst)
{
	struct stat st;
	struct dirent *e;
	char s[PATH_MAX], d[PATH_MAX], link[PATH_MAX];
	ssize_t n;
	DIR *dir;

	if (lstat(src, &st) < 0)
		die("%s:", src);
	if (S_ISLNK(st.st_mode)) {
		if ((n = readlink(src, link, sizeof(link) - 1)) < 0)
			die("readlink %s:", src);
		link[n] = '\0';
		if (symlink(link, dst) < 0)
			die("symlink %s:", dst);
		return;
	}
	if (S_ISREG(st.st_mode)) {
		if (mak4_copy_file(src, dst, st.st_mode & 0777) < 0)
			die("copy %s to %s:", src, dst);
		return;
	}
	if (!S_ISDIR(st.st_mode))
		return;
	if (mkdir(dst, st.st_mode & 0777 ? st.st_mode & 0777 : 0755) < 0 &&
	    errno != EEXIST)
		die("mkdir %s:", dst);
	if (!(dir = opendir(src)))
		die("opendir %s:", src);
	while ((e = readdir(dir))) {
		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
			continue;
		if (snprintf(s, sizeof(s), "%s/%s", src, e->d_name) >=
		            (int)sizeof(s) ||
		    snprintf(d, sizeof(d), "%s/%s", dst, e->d_name) >=
		            (int)sizeof(d))
			die("path too long: %s/%s", src, e->d_name);
		copy_tree(s, d);
	}
	closedir(dir);
}

static void
migrate_legacy_backups(const char *legacy)
{
	struct stat st;
	struct dirent *e;
	char src_dir[PATH_MAX], dst_dir[PATH_MAX], s[PATH_MAX], d[PATH_MAX];
	DIR *dir;

	if (snprintf(src_dir, sizeof(src_dir), "%s/backups", legacy) >=
	    (int)sizeof(src_dir))
		die("backup path too long");
	if (lstat(src_dir, &st) < 0 || !S_ISDIR(st.st_mode))
		return;
	if (!mak4_backups_dir(NULL, dst_dir, sizeof(dst_dir)))
		return;
	if (!(dir = opendir(src_dir)))
		die("opendir %s:", src_dir);
	mkdir_p(dst_dir);
	while ((e = readdir(dir))) {
		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
			continue;
		if (snprintf(s, sizeof(s), "%s/%s", src_dir, e->d_name) >=
		            (int)sizeof(s) ||
		    snprintf(d, sizeof(d), "%s/%s", dst_dir, e->d_name) >=
		            (int)sizeof(d))
			die("backup path too long: %s", e->d_name);
		if (lstat(d, &st) == 0)
			continue;
		if (rename(s, d) == 0)
			continue;
		if (errno != EXDEV)
			die("move %s to %s:", s, d);
		copy_tree(s, d);
	}
	closedir(dir);
}

static int
install_main(int argc, char **argv)
{
	const char *destdir = argc > 2 ? argv[2] : "";
	const char *prefix = argc > 1 ? argv[1] : "/usr/local";
	char base[PATH_MAX], legacy[PATH_MAX], resolved[PATH_MAX];
	char bindir[PATH_MAX], source[PATH_MAX], tmp[PATH_MAX],
		target[PATH_MAX];
	char *root;

	if (prefix[0] != '/' || !strcmp(prefix, "/") || strchr(prefix, '\n'))
		die("PREFIX must be an absolute directory");
	if (snprintf(base, sizeof(base), "%s%s", destdir, prefix) >=
	    (int)sizeof(base))
		die("PREFIX too long");
	if (snprintf(legacy, sizeof(legacy), "%s/libexec/mak4", base) >=
	    (int)sizeof(legacy))
		die("PREFIX too long");
	root = root_from_argv0(argv[0]);
	if (!strcmp(legacy, root) ||
	    (realpath(legacy, resolved) && !strcmp(resolved, root)))
		die("destination is the source tree");
	if (snprintf(source, sizeof(source), "%s/build/mak4", root) >=
	    (int)sizeof(source))
		die("source path too long");
	if (!is_file(source))
		die("%s is missing; run make first", source);
	snprintf(bindir, sizeof(bindir), "%s/bin", base);
	mkdir_p(bindir);
	if (snprintf(tmp, sizeof(tmp), "%s/.mak4.new.%d", bindir,
	             (int)getpid()) >= (int)sizeof(tmp) ||
	    snprintf(target, sizeof(target), "%s/mak4", bindir) >=
	            (int)sizeof(target))
		die("target path too long");
	unlink(tmp);
	if (mak4_copy_file(source, tmp, 0755) < 0)
		die("copy %s to %s:", source, tmp);
	if (rename(tmp, target) < 0) {
		int saved = errno;

		unlink(tmp);
		errno = saved;
		die("rename %s:", target);
	}
	install_manuals(root, base);
	if (!*destdir)
		migrate_legacy_backups(legacy);
	mak4_remove_tree(legacy, 1);
	if (!*destdir)
		write_line_file(root, "build/.install-prefix", prefix);
	free(root);
	fprintf(stderr, "Installed mak4 in %s%s\n", destdir, prefix);
	return 0;
}

int
main(int argc, char **argv)
{
	return install_main(argc, argv);
}
