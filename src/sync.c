/*
 * mak4-sync: copy files and mirror directory trees for the installer, in
 * place of rsync's local copies. Each file is written to a temporary in its
 * target directory and renamed into place, so a loaded dylib keeps its old
 * inode until the panel reloads it. Modes:
 *
 *   mak4-sync tree SRCDIR DESTDIR   copy SRCDIR into DESTDIR, then remove the
 *                                   DESTDIR entries that SRCDIR no longer has
 *   mak4-sync into DESTDIR FILE...  copy each FILE into DESTDIR
 *
 * Regular files and directories only; mode and mtime are preserved.
 */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static const char *name = "mak4-sync";

static void
fatal(const char *what)
{
	fprintf(stderr, "%s: %s: %s\n", name, what, strerror(errno));
	exit(1);
}

static void
join(char *out, size_t size, const char *dir, const char *base)
{
	int n;

	n = snprintf(out, size, "%s/%s", dir, base);
	if (n < 0 || (size_t)n >= size) {
		errno = ENAMETOOLONG;
		fatal(dir);
	}
}

static void
copy_file(const char *src, const char *dst)
{
	char tmp[PATH_MAX], buf[1 << 16], *p;
	struct stat st;
	struct timespec times[2];
	const char *slash;
	ssize_t r, w;
	int in, out, n, saved;

	if ((in = open(src, O_RDONLY)) < 0)
		fatal(src);
	if (fstat(in, &st) < 0)
		fatal(src);
	slash = strrchr(dst, '/');
	n = snprintf(tmp, sizeof tmp, "%.*s/.mak4sync.XXXXXX",
	    slash ? (int)(slash - dst) : 1, slash ? dst : ".");
	if (n < 0 || (size_t)n >= sizeof tmp) {
		errno = ENAMETOOLONG;
		fatal(dst);
	}
	if ((out = mkstemp(tmp)) < 0)
		fatal(dst);
	if (fchmod(out, st.st_mode & 07777) < 0)
		goto err;
	while ((r = read(in, buf, sizeof buf)) != 0) {
		if (r < 0) {
			if (errno == EINTR)
				continue;
			goto err;
		}
		for (p = buf; r > 0; p += w, r -= w) {
			if ((w = write(out, p, (size_t)r)) < 0) {
				if (errno == EINTR)
					w = 0;
				else
					goto err;
			}
		}
	}
	times[0].tv_sec = 0;
	times[0].tv_nsec = UTIME_OMIT;
	times[1].tv_sec = st.st_mtime;
	times[1].tv_nsec = 0;
	if (futimens(out, times) < 0)
		goto err;
	if (close(out) < 0) {
		out = -1;
		goto err;
	}
	close(in);
	if (rename(tmp, dst) < 0) {
		unlink(tmp);
		fatal(dst);
	}
	return;
err:
	saved = errno;
	if (out >= 0)
		close(out);
	close(in);
	unlink(tmp);
	errno = saved;
	fatal(dst);
}

static void
ensure_dir(const char *path, mode_t mode)
{
	if (mkdir(path, mode) < 0 && errno != EEXIST)
		fatal(path);
}

static void
sync_tree(const char *src, const char *dst)
{
	char sp[PATH_MAX], dp[PATH_MAX];
	struct dirent *e;
	struct stat st;
	DIR *d;

	if ((d = opendir(src)) == NULL)
		fatal(src);
	while ((e = readdir(d)) != NULL) {
		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
			continue;
		join(sp, sizeof sp, src, e->d_name);
		join(dp, sizeof dp, dst, e->d_name);
		if (stat(sp, &st) < 0)
			fatal(sp);
		if (S_ISDIR(st.st_mode)) {
			ensure_dir(dp, st.st_mode & 07777);
			sync_tree(sp, dp);
		} else if (S_ISREG(st.st_mode)) {
			copy_file(sp, dp);
		}
	}
	closedir(d);
}

static void
remove_tree(const char *path)
{
	char p[PATH_MAX];
	struct dirent *e;
	struct stat st;
	DIR *d;

	if (lstat(path, &st) < 0) {
		if (errno == ENOENT)
			return;
		fatal(path);
	}
	if (!S_ISDIR(st.st_mode)) {
		if (unlink(path) < 0)
			fatal(path);
		return;
	}
	if ((d = opendir(path)) == NULL)
		fatal(path);
	while ((e = readdir(d)) != NULL) {
		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
			continue;
		join(p, sizeof p, path, e->d_name);
		remove_tree(p);
	}
	closedir(d);
	if (rmdir(path) < 0)
		fatal(path);
}

/* Remove every DESTDIR entry that SRCDIR lacks, recursing into shared dirs. */
static void
prune(const char *src, const char *dst)
{
	char sp[PATH_MAX], dp[PATH_MAX];
	struct dirent *e;
	struct stat ss, ds;
	DIR *d;

	if ((d = opendir(dst)) == NULL)
		fatal(dst);
	while ((e = readdir(d)) != NULL) {
		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
			continue;
		join(sp, sizeof sp, src, e->d_name);
		join(dp, sizeof dp, dst, e->d_name);
		if (stat(sp, &ss) < 0) {
			if (errno != ENOENT)
				fatal(sp);
			remove_tree(dp);
			continue;
		}
		if (lstat(dp, &ds) < 0)
			fatal(dp);
		if (S_ISDIR(ds.st_mode)) {
			if (S_ISDIR(ss.st_mode))
				prune(sp, dp);
			else
				remove_tree(dp);
		}
	}
	closedir(d);
}

static int
usage(void)
{
	fprintf(stderr, "usage: %s tree SRCDIR DESTDIR\n"
	    "       %s into DESTDIR FILE...\n", name, name);
	return 2;
}

int
main(int argc, char *argv[])
{
	const char *slash, *base;
	char dp[PATH_MAX];
	int i;

	if (argc < 2)
		return usage();
	if (!strcmp(argv[1], "tree")) {
		if (argc != 4)
			return usage();
		sync_tree(argv[2], argv[3]);
		prune(argv[2], argv[3]);
	} else if (!strcmp(argv[1], "into")) {
		if (argc < 4)
			return usage();
		for (i = 3; i < argc; i++) {
			slash = strrchr(argv[i], '/');
			base = slash ? slash + 1 : argv[i];
			join(dp, sizeof dp, argv[2], base);
			copy_file(argv[i], dp);
		}
	} else {
		return usage();
	}
	return 0;
}
