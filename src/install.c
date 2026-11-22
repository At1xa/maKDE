/* Install prebuilt runtimes; leave user settings and restore backups intact. */
#define _DARWIN_C_SOURCE

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <glob.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/clonefile.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include "asset-path.h"
#include "util.h"

#define LEN(a) (sizeof(a) / sizeof(*(a)))

char *argv0 = "install";

static int
is_dir(const char *path)
{
	struct stat st;

	return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static int
is_file(const char *path)
{
	struct stat st;

	return stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

static void
remove_tree(const char *path)
{
 mak4_remove_tree(path, 1);
}

static void
write_file(const char *path, const char *text)
{
	size_t done = 0, length = strlen(text);
	ssize_t n;
	int fd;

	if ((fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666)) < 0)
		die("%s:", path);
	while (done < length) {
		n = write(fd, text + done, length - done);
		if (n < 0) {
			if (errno == EINTR)
				continue;
			die("%s:", path);
		}
		done += (size_t)n;
	}
	if (close(fd) < 0)
		die("%s:", path);
}
static void
copy_file(const char *src, const char *dst)
{
	if (mak4_copy_file(src, dst, 0644) < 0)
		die("copy %s to %s:", src, dst);
}

static int
in_path(const char *name)
{
	const char *end, *path, *p;
	char *candidate;
	size_t length;

	path = getenv("PATH");
	if (!path)
		path = "";
	for (p = path;; p = end + 1) {
		end = strchr(p, ':');
		length = end ? (size_t)(end - p) : strlen(p);
		if (length)
			candidate = pathf("%.*s/%s", (int)length, p, name);
		else
			candidate = pathf("./%s", name);
		if (access(candidate, X_OK) == 0) {
			free(candidate);
			return 1;
		}
		free(candidate);
		if (!end)
			break;
	}
	return 0;
}

static int
run(char *const argv[], const char *dir, int out)
{
	pid_t pid;
	int status;

	if ((pid = fork()) < 0)
		die("fork:");
	if (!pid) {
		if (dir && chdir(dir) < 0) {
			fprintf(stderr, "install: %s: %s\n", dir,
			        strerror(errno));
			_exit(127);
		}
		if (out >= 0 && dup2(out, STDOUT_FILENO) < 0) {
			fprintf(stderr, "install: dup2: %s\n",
			        strerror(errno));
			_exit(127);
		}
		execv(argv[0], argv);
		fprintf(stderr, "install: %s: %s\n", argv[0], strerror(errno));
		_exit(127);
	}
	while (waitpid(pid, &status, 0) < 0) {
		if (errno != EINTR)
			die("waitpid:");
	}
	if (WIFEXITED(status))
		return WEXITSTATUS(status);
	return 128 + WTERMSIG(status);
}

static void
run_checked(char *const argv[])
{
	int rc = run(argv, NULL, -1);

	if (rc)
		exit(rc);
}

static void
sync_tree(const char *sync, const char *src, const char *dst)
{
	char *argv[] = {(char *)sync, "tree", (char *)src, (char *)dst, NULL};

	run_checked(argv);
}

static void
sync_into(const char *sync, const char *dst, char **files, size_t count)
{
	struct vec a = {0};
	size_t i;

	if (!count)
		return;
	vpush(&a, sync);
	vpush(&a, "into");
	vpush(&a, dst);
	for (i = 0; i < count; i++)
		vpush(&a, files[i]);
	run_checked(vargv(&a));
	vfree(&a);
}

static void
read_lines(const char *path, struct vec *lines)
{
	FILE *file;
	char *line = NULL;
	size_t capacity = 0;
	ssize_t n;

	if (!(file = fopen(path, "r")))
		die("%s:", path);
	while ((n = getline(&line, &capacity, file)) >= 0) {
		if (n && line[n - 1] == '\n')
			line[--n] = '\0';
		vpush(lines, line);
	}
	free(line);
	if (ferror(file))
		die("%s:", path);
	fclose(file);
}

static int
has_line(const struct vec *lines, const char *want)
{
	size_t i;

	for (i = 0; i < lines->n; i++)
		if (!strcmp(lines->v[i], want))
			return 1;
	return 0;
}

static void
prune_build(const char *dir, const struct vec *manifest)
{
	struct dirent *entry;
	struct stat st;
	char *name, *path;
	DIR *d;

	if (!(d = opendir(dir)))
		die("%s:", dir);
	while ((entry = readdir(d))) {
		if (entry->d_name[0] == '.')
			continue;
		path = pathf("%s/%s", dir, entry->d_name);
		if (stat(path, &st) < 0 || !S_ISREG(st.st_mode)) {
			free(path);
			continue;
		}
		name = pathf("build/%s", entry->d_name);
		if (!has_line(manifest, name) && unlink(path) < 0 &&
		    errno != ENOENT)
			die("%s:", path);
		free(name);
		free(path);
	}
	closedir(d);
}

static void
copy_file_nondestructive(const char *src, const char *dst)
{
	struct stat st;

	if (lstat(dst, &st) == 0)
		return;
	if (lstat(src, &st) < 0)
		return;
	if (S_ISLNK(st.st_mode)) {
		char target[PATH_MAX];
		ssize_t n = readlink(src, target, sizeof(target) - 1);

		if (n > 0) {
			target[n] = '\0';
			(void)symlink(target, dst);
		}
		return;
	}
	if (!S_ISREG(st.st_mode))
		return;
	if (clonefile(src, dst, 0) == 0)
		return;
	if (errno == EEXIST)
		return;
	copy_file(src, dst);
}

static void
copy_tree_nondestructive(const char *src, const char *dst)
{
	DIR *d;
	struct dirent *entry;
	struct stat st;
	char *sp, *dp;

	if (!is_dir(src))
		return;
	mkdir_p(dst);
	if (!(d = opendir(src)))
		return;
	while ((entry = readdir(d))) {
		if (!strcmp(entry->d_name, ".") ||
		    !strcmp(entry->d_name, "..") ||
		    !strcmp(entry->d_name, ".git") ||
		    !strcmp(entry->d_name, ".DS_Store") ||
		    !strcmp(entry->d_name, "autotests"))
			continue;
		sp = pathf("%s/%s", src, entry->d_name);
		dp = pathf("%s/%s", dst, entry->d_name);
		if (lstat(sp, &st) == 0) {
			if (S_ISDIR(st.st_mode))
				copy_tree_nondestructive(sp, dp);
			else
				copy_file_nondestructive(sp, dp);
		}
		free(sp);
		free(dp);
	}
	closedir(d);
}

static char *
kde_checkout_dir(const char *root, const char *name)
{
	char *path = pathf("%s/vendor/%s", root, name);

	if (is_dir(path))
		return path;
	free(path);
	path = pathf("%s/%s", root, name);
	if (is_dir(path))
		return path;
	free(path);
	return NULL;
}

static void
install_kde_themes(const char *root, const char *base, const char *destdir)
{
	char data_buf[PATH_MAX];
	char *oxygen_dir, *icons_dir, *plasma_dir;
	char *src, *dst;
	const char *env_data = getenv("MAK4_DATA_DIR");
	DIR *d;
	struct dirent *entry;

	oxygen_dir = kde_checkout_dir(root, "oxygen");
	icons_dir = kde_checkout_dir(root, "oxygen-icons");
	plasma_dir = kde_checkout_dir(root, "libplasma");
	if (!oxygen_dir && !icons_dir && !plasma_dir) {
		free(oxygen_dir);
		free(icons_dir);
		free(plasma_dir);
		return;
	}
	if (env_data && *env_data) {
		snprintf(data_buf, sizeof(data_buf), "%s", env_data);
	} else if (destdir && *destdir) {
		snprintf(data_buf, sizeof(data_buf), "%s/share/mak4", base);
	} else if (!mak4_kde_data_dir(data_buf, sizeof(data_buf))) {
		free(oxygen_dir);
		free(icons_dir);
		free(plasma_dir);
		return;
	}
	dst = pathf("%s/plasma/desktoptheme", data_buf);
	mkdir_p(dst);
	free(dst);
	dst = pathf("%s/icons", data_buf);
	mkdir_p(dst);
	free(dst);
	dst = pathf("%s/color-schemes", data_buf);
	mkdir_p(dst);
	free(dst);
	dst = pathf("%s/plasma/look-and-feel", data_buf);
	mkdir_p(dst);
	free(dst);
	if (oxygen_dir) {
		src = pathf("%s/desktoptheme/oxygen", oxygen_dir);
		dst = pathf("%s/plasma/desktoptheme/oxygen", data_buf);
		copy_tree_nondestructive(src, dst);
		free(src);
		free(dst);

		src = pathf("%s/lookandfeel/org.kde.oxygen", oxygen_dir);
		dst = pathf("%s/plasma/look-and-feel/org.kde.oxygen", data_buf);
		copy_tree_nondestructive(src, dst);
		free(src);
		free(dst);

		src = pathf("%s/color-schemes", oxygen_dir);
		if ((d = opendir(src))) {
			while ((entry = readdir(d))) {
				size_t len = strlen(entry->d_name);

				if (len > 7 &&
				    !strcmp(entry->d_name + len - 7, ".colors")) {
					char *sp = pathf("%s/%s", src,
					    entry->d_name);
					char *dp = pathf("%s/color-schemes/%s",
					    data_buf, entry->d_name);
					copy_file_nondestructive(sp, dp);
					free(sp);
					free(dp);
				}
			}
			closedir(d);
		}
		free(src);
	}
	if (plasma_dir) {
		src = pathf("%s/src/desktoptheme/breeze", plasma_dir);
		dst = pathf("%s/plasma/desktoptheme/breeze", data_buf);
		copy_tree_nondestructive(src, dst);
		free(src);
		free(dst);
	}
	if (icons_dir) {
		dst = pathf("%s/icons/oxygen", data_buf);
		copy_tree_nondestructive(icons_dir, dst);
		free(dst);
	}
	free(oxygen_dir);
	free(icons_dir);
	free(plasma_dir);
}

/* Install man/manN/NAME.N as share/man/manN/NAME.N. */
static void
install_manuals(const char *root, const char *base)
{
	struct dirent *entry;
	char *dir, *source, *target;
	DIR *d;
	int n;

	for (n = 1; n <= 9; n++) {
		dir = pathf("%s/man/man%d", root, n);
		if (!(d = opendir(dir))) {
			free(dir);
			continue;
		}
		target = pathf("%s/share/man/man%d", base, n);
		mkdir_p(target);
		free(target);
		while ((entry = readdir(d))) {
			if (entry->d_name[0] == '.')
				continue;
			source = pathf("%s/%s", dir, entry->d_name);
			target = pathf("%s/share/man/man%d/%s", base, n,
			               entry->d_name);
			copy_file(source, target);
			free(source);
			free(target);
		}
		closedir(d);
		free(dir);
	}
}

static void
add_glob(struct vec *a, const char *root, const char *pattern)
{
	glob_t matches;
	char *full;
	size_t i, root_len;
	int rc;

	full = pathf("%s/%s", root, pattern);
	root_len = strlen(root);
	if (root[root_len - 1] != '/')
		root_len++;
	rc = glob(full, 0, NULL, &matches);
	free(full);
	if (!rc) {
		for (i = 0; i < matches.gl_pathc; i++) {
			const char *match = matches.gl_pathv[i];

			if (strlen(match) > root_len)
				vpush(a, match + root_len);
			else
				vpush(a, match);
		}
		globfree(&matches);
	} else if (rc != GLOB_NOMATCH) {
		die("glob %s", pattern);
	}
}

static void
strip_component(char *path)
{
	char *slash = strrchr(path, '/');

	if (!slash)
		return;
	if (slash == path)
		slash[1] = '\0';
	else
		*slash = '\0';
}

static char *
root_from_argv0(const char *arg)
{
	char cwd[PATH_MAX], *full, *probe, *root;
	const char *env;

	if (strchr(arg, '/')) {
		if (arg[0] == '/') {
			full = copy_string(arg);
		} else {
			if (!getcwd(cwd, sizeof(cwd)))
				die("getcwd:");
			full = pathf("%s/%s", cwd, arg);
		}
		strip_component(full);
		strip_component(full);
		if ((root = realpath(full, NULL))) {
			probe = pathf("%s/Makefile", root);
			if (is_file(probe)) {
				free(probe);
				free(full);
				return root;
			}
			free(probe);
			free(root);
		}
		free(full);
	}
	if ((env = getenv("MAK4_ROOT")) && *env) {
		if ((root = realpath(env, NULL)))
			return root;
	}
	if (is_file("build/.production-manifest")) {
		if (getcwd(cwd, sizeof(cwd)) && (root = realpath(cwd, NULL)))
			return root;
	}
	if (!getcwd(cwd, sizeof(cwd)))
		die("getcwd:");
	return copy_string(cwd);
}

static void
build_receipt(const char *root, const char *hash, const char *path,
              const struct vec *files)
{
	struct vec a = {0};
	size_t i;
	int fd, rc;

	vpush(&a, hash);
	vpush(&a, "-a");
	vpush(&a, "256");
	for (i = 0; i < files->n; i++)
		vpush(&a, files->v[i]);
	add_glob(&a, root, "src/*.sh");
	add_glob(&a, root, "src/*.lua");
	vpush(&a, "src/status-owners");
	vpush(&a, "src/runtime");
	add_glob(&a, root, "config/*.json");
	if ((fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666)) < 0)
		die("%s:", path);
	rc = run(vargv(&a), root, fd);
	if (close(fd) < 0)
		die("%s:", path);
	vfree(&a);
	if (rc)
		exit(rc);
}

static int
install_main(int argc, char **argv)
{
	static const char *dirs[] = {"src", "config", "themes", "profiles"};
	static const char *unwanted[] = {
		"sources", "build-icons.sh", "build-tray.sh", ".DS_Store"
	};
	const char *destdir, *env_hash, *env_sync, *prefix;
	struct vec manifest = {0}, receipt = {0}, sources = {0};
	struct stat st;
	char *base, *destination, *hash, *path, *root, *source, *sync, *target;
	size_t i;

	prefix = argc > 1 ? argv[1] : "/usr/local";
	destdir = argc > 2 ? argv[2] : "";
	if (!in_path("luajit"))
		die("LuaJIT is required for panel lifecycle commands");
	if (prefix[0] != '/' || !strcmp(prefix, "/") ||
	    strchr(prefix, '\n'))
		die("PREFIX must be an absolute directory");
	base = pathf("%s%s", destdir, prefix);
	destination = pathf("%s/libexec/mak4", base);
	root = root_from_argv0(argv[0]);
	if (!strcmp(destination, root))
		die("destination is the source tree");
	env_sync = getenv("MAK4_SYNC");
	sync = (env_sync && *env_sync) ? copy_string(env_sync)
	                               : pathf("%s/build/mak4-sync", root);
	env_hash = getenv("MAK4_HASH");
	hash = (env_hash && *env_hash) ? copy_string(env_hash)
	                               : pathf("%s/build/mak4-hash", root);
	if (access(sync, X_OK) < 0)
		die("%s is missing; run make first", sync);
	mkdir_p(destination);
	path = pathf("%s/bin", base);
	mkdir_p(path);
	free(path);
	for (i = 0; i < LEN(dirs); i++) {
		source = pathf("%s/%s", root, dirs[i]);
		target = pathf("%s/%s", destination, dirs[i]);
		mkdir_p(target);
		sync_tree(sync, source, target);
		free(source);
		free(target);
	}
	source = pathf("%s/assets", root);
	target = pathf("%s/assets", destination);
	mkdir_p(target);
	sync_tree(sync, source, target);
	free(source);
	free(target);
	for (i = 0; i < LEN(unwanted); i++) {
		path = pathf("%s/assets/%s", destination, unwanted[i]);
		remove_tree(path);
		free(path);
	}
	path = pathf("%s/build", destination);
	mkdir_p(path);
	free(path);
	/* Earlier installs kept Markdown documentation here. */
	path = pathf("%s/research", destination);
	remove_tree(path);
	free(path);
	path = pathf("%s/PANEL_CHECKLIST.md", destination);
	(void)unlink(path);
	free(path);
	path = pathf("%s/build/.production-manifest", root);
	if (!is_file(path))
		die("%s is missing; run make first", path);
	read_lines(path, &manifest);
	free(path);
	path = pathf("%s/build", destination);
	prune_build(path, &manifest);
	free(path);
	for (i = 0; i < manifest.n; i++) {
		const char *binary = manifest.v[i];

		if (!*binary)
			continue;
		if (strncmp(binary, "build/", 6))
			die("unexpected manifest entry: %s", binary);
		source = pathf("%s/%s", root, binary);
		if (stat(source, &st) < 0 || !S_ISREG(st.st_mode))
			die("%s is missing; run make first", source);
		vpush_owned(&sources, source);
		vpush(&receipt, binary);
	}
	if (sources.n) {
		target = pathf("%s/build", destination);
		sync_into(sync, target, sources.v, sources.n);
		free(target);
	}
	vfree(&sources);
	path = pathf("%s/backups", destination);
	if (!is_dir(path)) {
		mkdir_p(path);
		source = pathf("%s/backups", root);
		if (!*destdir && is_dir(source))
			sync_tree(sync, source, path);
		free(source);
	}
	free(path);
	source = pathf("%s/build/mak4", root);
	sync_into(sync, destination, &source, 1);
	free(source);
	path = pathf("%s/.source-root", destination);
	target = pathf("%s\n", root);
	write_file(path, target);
	free(path);
	free(target);
	path = pathf("%s/.installed", destination);
	target = pathf("%s\n", prefix);
	write_file(path, target);
	free(path);
	free(target);
	path = pathf("%s/.build-receipt", destination);
	build_receipt(root, hash, path, &receipt);
	free(path);
	path = pathf("%s/bin/.mak4.new", base);
	(void)unlink(path);
	if (symlink("../libexec/mak4/mak4", path) < 0)
		die("%s:", path);
	target = pathf("%s/bin/mak4", base);
	if (rename(path, target) < 0)
		die("%s:", target);
	free(path);
	free(target);
	install_manuals(root, base);
	install_kde_themes(root, base, destdir);
	if (!*destdir) {
		path = pathf("%s/build/.install-prefix", root);
		target = pathf("%s\n", prefix);
		write_file(path, target);
		free(path);
		free(target);
	}
	vfree(&manifest);
	vfree(&receipt);
	free(base);
	free(destination);
	free(hash);
	free(root);
	free(sync);
	fprintf(stderr, "Installed mak4 in %s%s\n", destdir, prefix);
	return 0;
}

int
main(int argc, char **argv)
{
	return install_main(argc, argv);
}
