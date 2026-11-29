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
#define remove_tree(p) mak4_remove_tree((p), 1)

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
write_file(const char *path, const char *text)
{
	if (mak4_write_text(path, text) < 0)
		die("%s:", path);
}

static void
write_line_file(const char *dir, const char *name, const char *val)
{
	char path[PATH_MAX], text[PATH_MAX];

	snprintf(path, sizeof(path), "%s/%s", dir, name);
	snprintf(text, sizeof(text), "%s\n", val);
	write_file(path, text);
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
	const char *end, *path = getenv("PATH"), *p;
	char candidate[PATH_MAX];
	size_t length;

	for (p = path ? path : "";; p = end + 1) {
		end = strchr(p, ':');
		length = end ? (size_t)(end - p) : strlen(p);
		snprintf(candidate, sizeof(candidate), "%.*s/%s",
		    (int)(length ? length : 1), length ? p : ".", name);
		if (access(candidate, X_OK) == 0)
			return 1;
		if (!end)
			break;
	}
	return 0;
}

static int
run(char *const argv[], const char *dir, int out)
{
	pid_t pid = fork();
	int status;

	if (pid < 0)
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
	while (waitpid(pid, &status, 0) < 0)
		if (errno != EINTR)
			die("waitpid:");
	return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
}

static void
sync_into(const char *sync, const char *dst, char **files, size_t count)
{
	struct vec a = {0};
	int rc;

	if (!count)
		return;
	vpush(&a, sync);
	vpush(&a, "into");
	vpush(&a, dst);
	vpushv(&a, (int)count, files);
	rc = run(vargv(&a), NULL, -1);
	vfree(&a);
	if (rc)
		exit(rc);
}

static void
read_lines(const char *path, struct vec *lines)
{
	FILE *file = fopen(path, "r");
	char *line = NULL;
	size_t capacity = 0;
	ssize_t n;

	if (!file)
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
	char name[PATH_MAX], path[PATH_MAX];
	DIR *d = opendir(dir);

	if (!d)
		die("%s:", dir);
	while ((entry = readdir(d))) {
		if (entry->d_name[0] == '.')
			continue;
		snprintf(path, sizeof(path), "%s/%s", dir, entry->d_name);
		if (stat(path, &st) == 0 && S_ISREG(st.st_mode)) {
			snprintf(name, sizeof(name), "build/%s", entry->d_name);
			if (!has_line(manifest, name) && unlink(path) < 0 &&
			    errno != ENOENT)
				die("%s:", path);
		}
	}
	closedir(d);
}

static void
copy_file_nondestructive(const char *src, const char *dst)
{
	struct stat st;

	if (lstat(dst, &st) == 0 || lstat(src, &st) < 0)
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
	if (S_ISREG(st.st_mode) &&
	    clonefile(src, dst, 0) != 0 && errno != EEXIST)
		copy_file(src, dst);
}

static void
copy_tree_nondestructive(const char *src, const char *dst)
{
	DIR *d;
	struct dirent *entry;
	struct stat st;
	char sp[PATH_MAX], dp[PATH_MAX];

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
		snprintf(sp, sizeof(sp), "%s/%s", src, entry->d_name);
		snprintf(dp, sizeof(dp), "%s/%s", dst, entry->d_name);
		if (lstat(sp, &st) == 0) {
			if (S_ISDIR(st.st_mode))
				copy_tree_nondestructive(sp, dp);
			else
				copy_file_nondestructive(sp, dp);
		}
	}
	closedir(d);
}

static int
kde_checkout_dir(const char *root, const char *name, char *out, size_t size)
{
	const char *env = getenv("MAK4_VENDOR_DIR");

	if (env && *env) {
		snprintf(out, size, "%s/%s", env, name);
		if (is_dir(out))
			return 1;
	}
	snprintf(out, size, "%s/vendor/%s", root, name);
	if (is_dir(out))
		return 1;
	snprintf(out, size, "%s/%s", root, name);
	return is_dir(out);
}

static void
install_kde_themes(const char *root, const char *base, const char *destdir)
{
	static const char *subdirs[] = {
		"plasma/desktoptheme",
		"icons",
		"color-schemes",
		"plasma/look-and-feel",
	};
	static const struct {
		const char *repo, *src, *dst;
	} maps[] = {
		{ "oxygen", "desktoptheme/oxygen",
		  "plasma/desktoptheme/oxygen" },
		{ "oxygen", "desktoptheme/air", "plasma/desktoptheme/air" },
		{ "oxygen", "lookandfeel/org.kde.oxygen",
		  "plasma/look-and-feel/org.kde.oxygen" },
		{ "oxygen", "lookandfeel/org.kde.oxygenlight",
		  "plasma/look-and-feel/org.kde.oxygenlight" },
		{ "oxygen", "lookandfeel/org.kde.air",
		  "plasma/look-and-feel/org.kde.air" },
		{ "libplasma", "src/desktoptheme/breeze",
		  "plasma/desktoptheme/breeze" },
		{ "libplasma", "src/desktoptheme/breeze-light",
		  "plasma/desktoptheme/breeze-light" },
		{ "libplasma", "src/desktoptheme/breeze-dark",
		  "plasma/desktoptheme/breeze-dark" },
		{ "oxygen-icons", NULL, "icons/oxygen" },
	};
	char data_buf[PATH_MAX], repo[PATH_MAX], src[PATH_MAX], dst[PATH_MAX];
	char sp[PATH_MAX], dp[PATH_MAX];
	const char *env_data = getenv("MAK4_DATA_DIR");
	DIR *d;
	struct dirent *entry;
	size_t i, len, any = 0;

	for (i = 0; i < LEN(maps); i++)
		any |= kde_checkout_dir(root, maps[i].repo, repo, sizeof(repo));
	if (!any)
		return;
	if (env_data && *env_data)
		snprintf(data_buf, sizeof(data_buf), "%s", env_data);
	else if (destdir && *destdir)
		snprintf(data_buf, sizeof(data_buf), "%s/share/mak4", base);
	else if (!mak4_kde_data_dir(data_buf, sizeof(data_buf)))
		return;
	for (i = 0; i < LEN(subdirs); i++) {
		snprintf(dst, sizeof(dst), "%s/%s", data_buf, subdirs[i]);
		mkdir_p(dst);
	}
	for (i = 0; i < LEN(maps); i++) {
		if (!kde_checkout_dir(root, maps[i].repo, repo, sizeof(repo)))
			continue;
		if (maps[i].src)
			snprintf(src, sizeof(src), "%s/%s", repo, maps[i].src);
		else
			snprintf(src, sizeof(src), "%s", repo);
		snprintf(dst, sizeof(dst), "%s/%s", data_buf, maps[i].dst);
		copy_tree_nondestructive(src, dst);
	}
	if (kde_checkout_dir(root, "oxygen", repo, sizeof(repo))) {
		snprintf(src, sizeof(src), "%s/color-schemes", repo);
		d = opendir(src);
		while (d && (entry = readdir(d))) {
			len = strlen(entry->d_name);
			if (len <= 7 ||
			    strcmp(entry->d_name + len - 7, ".colors"))
				continue;
			snprintf(sp, sizeof(sp), "%s/%s", src, entry->d_name);
			snprintf(dp, sizeof(dp), "%s/color-schemes/%s",
			    data_buf, entry->d_name);
			copy_file_nondestructive(sp, dp);
		}
		if (d)
			closedir(d);
	}
}

/* Install man/manN/NAME.N as share/man/manN/NAME.N. */
static void
install_manuals(const char *root, const char *base)
{
	struct dirent *entry;
	char dir[PATH_MAX], source[PATH_MAX], target[PATH_MAX], dst[PATH_MAX];
	DIR *d;
	int n;

	for (n = 1; n <= 9; n++) {
		snprintf(dir, sizeof(dir), "%s/man/man%d", root, n);
		if (!(d = opendir(dir)))
			continue;
		snprintf(target, sizeof(target), "%s/share/man/man%d", base, n);
		mkdir_p(target);
		while ((entry = readdir(d))) {
			if (entry->d_name[0] == '.')
				continue;
			snprintf(source, sizeof(source), "%s/%s", dir,
			    entry->d_name);
			snprintf(dst, sizeof(dst), "%s/%s", target,
			    entry->d_name);
			copy_file(source, dst);
		}
		closedir(d);
	}
}

static void
add_glob(struct vec *a, const char *root, const char *pattern)
{
	glob_t matches;
	char full[PATH_MAX];
	size_t i, root_len = strlen(root);
	int rc;

	snprintf(full, sizeof(full), "%s/%s", root, pattern);
	if (root_len && root[root_len - 1] != '/')
		root_len++;
	rc = glob(full, 0, NULL, &matches);
	if (!rc) {
		for (i = 0; i < matches.gl_pathc; i++) {
			const char *match = matches.gl_pathv[i];

			vpush(a, strlen(match) > root_len ? match + root_len
			                                  : match);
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

	if (slash)
		slash[slash == path ? 1 : 0] = '\0';
}

static char *
root_from_argv0(const char *arg)
{
	char cwd[PATH_MAX], full[PATH_MAX], probe[PATH_MAX], resolved[PATH_MAX];
	const char *env;

	if (!getcwd(cwd, sizeof(cwd)))
		die("getcwd:");
	if (strchr(arg, '/')) {
		snprintf(full, sizeof(full), "%s%s%s", arg[0] == '/' ? "" : cwd,
		    arg[0] == '/' ? "" : "/", arg);
		strip_component(full);
		strip_component(full);
		if (realpath(full, resolved) &&
		    snprintf(probe, sizeof(probe), "%s/Makefile", resolved) > 0
		    && is_file(probe))
			return copy_string(resolved);
	}
	if ((env = getenv("MAK4_ROOT")) && *env && realpath(env, resolved))
		return copy_string(resolved);
	if (is_file("build/.production-manifest") && realpath(cwd, resolved))
		return copy_string(resolved);
	return copy_string(cwd);
}

static void
build_receipt(const char *root, const char *hash, const char *path,
    const struct vec *files)
{
	struct vec a = {0};
	int fd, rc;

	vpush(&a, hash);
	vpush(&a, "-a");
	vpush(&a, "256");
	vpushv(&a, (int)files->n, files->v);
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
	static const char *dirs[] = {"src", "config", "themes", "profiles",
	    "assets"};
	static const char *stale[] = {
	    "assets/sources", "assets/build-icons.sh", "assets/build-tray.sh",
	    "assets/.DS_Store", "research", "PANEL_CHECKLIST.md",
	};
	const char *destdir = argc > 2 ? argv[2] : "";
	const char *prefix = argc > 1 ? argv[1] : "/usr/local";
	const char *env;
	struct vec manifest = {0}, receipt = {0}, sources = {0};
	struct stat st;
	char base[PATH_MAX], destination[PATH_MAX], hash[PATH_MAX];
	char path[PATH_MAX], source[PATH_MAX], sync[PATH_MAX], target[PATH_MAX];
	char *root, *one;
	size_t i;
	int rc;

	if (!in_path("luajit"))
		die("LuaJIT is required for panel lifecycle commands");
	if (prefix[0] != '/' || !strcmp(prefix, "/") || strchr(prefix, '\n'))
		die("PREFIX must be an absolute directory");
	snprintf(base, sizeof(base), "%s%s", destdir, prefix);
	snprintf(destination, sizeof(destination), "%s/libexec/mak4", base);
	root = root_from_argv0(argv[0]);
	if (!strcmp(destination, root))
		die("destination is the source tree");
	for (i = 0; i < 2; i++) {
		static const char *envs[2] = {"MAK4_SYNC", "MAK4_HASH"};
		static const char *defs[2] = {"mak4-sync", "mak4-hash"};
		char *dst = i ? hash : sync;

		if ((env = getenv(envs[i])) && *env)
			snprintf(dst, PATH_MAX, "%s", env);
		else
			snprintf(dst, PATH_MAX, "%s/build/%s", root, defs[i]);
	}
	if (access(sync, X_OK) < 0)
		die("%s is missing; run make first", sync);
	mkdir_p(destination);
	snprintf(path, sizeof(path), "%s/bin", base);
	mkdir_p(path);
	for (i = 0; i < LEN(dirs); i++) {
		snprintf(source, sizeof(source), "%s/%s", root, dirs[i]);
		snprintf(target, sizeof(target), "%s/%s", destination, dirs[i]);
		mkdir_p(target);
		if ((rc = run((char *[]){sync, "tree", source, target, NULL},
		    NULL, -1)))
			return rc;
	}
	for (i = 0; i < LEN(stale); i++) {
		snprintf(path, sizeof(path), "%s/%s", destination, stale[i]);
		remove_tree(path);
	}
	snprintf(path, sizeof(path), "%s/build/.production-manifest", root);
	if (!is_file(path))
		die("%s is missing; run make first", path);
	read_lines(path, &manifest);
	snprintf(path, sizeof(path), "%s/build", destination);
	mkdir_p(path);
	prune_build(path, &manifest);
	for (i = 0; i < manifest.n; i++) {
		const char *binary = manifest.v[i];

		if (!*binary)
			continue;
		if (strncmp(binary, "build/", 6))
			die("unexpected manifest entry: %s", binary);
		snprintf(source, sizeof(source), "%s/%s", root, binary);
		if (stat(source, &st) < 0 || !S_ISREG(st.st_mode))
			die("%s is missing; run make first", source);
		vpush(&sources, source);
		vpush(&receipt, binary);
	}
	sync_into(sync, path, sources.v, sources.n);
	vfree(&sources);
	snprintf(path, sizeof(path), "%s/backups", destination);
	if (!is_dir(path)) {
		mkdir_p(path);
		snprintf(source, sizeof(source), "%s/backups", root);
		if (!*destdir && is_dir(source) &&
		    (rc = run((char *[]){sync, "tree", source, path, NULL},
		    NULL, -1)))
			return rc;
	}
	snprintf(source, sizeof(source), "%s/build/mak4", root);
	one = source;
	sync_into(sync, destination, &one, 1);
	write_line_file(destination, ".source-root", root);
	write_line_file(destination, ".installed", prefix);
	snprintf(path, sizeof(path), "%s/.build-receipt", destination);
	build_receipt(root, hash, path, &receipt);
	snprintf(path, sizeof(path), "%s/bin/.mak4.new", base);
	(void)unlink(path);
	if (symlink("../libexec/mak4/mak4", path) < 0)
		die("%s:", path);
	snprintf(target, sizeof(target), "%s/bin/mak4", base);
	if (rename(path, target) < 0)
		die("%s:", target);
	install_manuals(root, base);
	install_kde_themes(root, base, destdir);
	if (!*destdir)
		write_line_file(root, "build/.install-prefix", prefix);
	vfree(&manifest);
	vfree(&receipt);
	free(root);
	fprintf(stderr, "Installed mak4 in %s%s\n", destdir, prefix);
	return 0;
}

int
main(int argc, char **argv)
{
	return install_main(argc, argv);
}
