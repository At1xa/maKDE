#define _DARWIN_C_SOURCE
/*
 * Fail-fast helpers: every error ends the program with a message.
 * die("open %s:", path) prints "prog: open x: <system reason>"; a message
 * ending in ':' gets strerror(errno) appended.
 */
#include <copyfile.h>
#include <ctype.h>
#include <dirent.h>
#include <dispatch/dispatch.h>
#include <errno.h>
#include <fcntl.h>
#include <libproc.h>
#include <limits.h>
#include <math.h>
#include <pthread.h>
#include <signal.h>
#include <spawn.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/clonefile.h>
#include <sys/event.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <sys/time.h>
#include <sys/types.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "util.h"
extern char **environ;
__attribute__((weak)) char *argv0 = "mkd";
static int
close_err(int fd, int rc)
{
	int saved = errno;
	if (close(fd) < 0 && !rc) {
		rc = -1;
		saved = errno;
	}
	errno = saved;
	return rc;
}
void
die(const char *fmt, ...)
{
	va_list ap;
	int saved = errno;
	fprintf(stderr, "%s: ", argv0 ? argv0 : "mkd");
	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
	if (fmt[0] && fmt[strlen(fmt) - 1] == ':')
		fprintf(stderr, " %s", strerror(saved));
	fputc('\n', stderr);
	exit(1);
}
void *
ecalloc(size_t n, size_t size)
{
	void *p = calloc(n, size);
	if (!p)
		die("calloc:");
	return p;
}
void *
emalloc(size_t size)
{
	void *p = malloc(size);
	if (!p)
		die("malloc:");
	return p;
}
void *
erealloc(void *p, size_t size)
{
	if (!(p = realloc(p, size)))
		die("realloc:");
	return p;
}
int
mkd_stat_is(const char *path, mode_t mask)
{
	struct stat st;
	return path && *path && !stat(path, &st) &&
	       (!mask || (st.st_mode & S_IFMT) == mask);
}
int
mkd_file_exists(const char *path)
{
	return path && *path && !access(path, F_OK);
}
int
mkd_dir_exists(const char *path)
{
	return mkd_stat_is(path, S_IFDIR);
}
int
mkd_copy_file(const char *src, const char *dst, unsigned mode)
{
	struct stat st;
	int in, out, saved, result = -1;
	if ((in = open(src, O_RDONLY)) < 0)
		return -1;
	if (!fstat(in, &st) &&
	    (out = open(dst, O_WRONLY | O_CREAT | O_TRUNC,
	                mode ? mode : (unsigned)st.st_mode & 07777)) >= 0) {
		result = fcopyfile(in, out, NULL, COPYFILE_DATA);
		if (!result && mode)
			result = fchmod(out, mode);
		result = close_err(out, result);
	}
	saved = errno;
	close(in);
	errno = saved;
	return result;
}
int
mkd_copy_atomic(const char *src, const char *dst, unsigned mode, int use_clone)
{
	static unsigned seq;
	unsigned id = __atomic_fetch_add(&seq, 1, __ATOMIC_RELAXED);
	char *tmp = pathf("%s.tmp.%d.%u", dst, (int)getpid(), id);
	int rc;

	unlink(tmp);
	rc = ((use_clone && !clonefile(src, tmp, 0)) ||
	      !mkd_copy_file(src, tmp, mode)) &&
	                     !rename(tmp, dst) ?
	             0 :
	             -1;
	if (rc < 0)
		unlink(tmp);
	free(tmp);
	return rc;
}
int
mkd_copy_tree(const char *src, const char *dst, int overwrite)
{
	struct stat st;
	struct dirent *e;
	DIR *dir;
	char link[PATH_MAX], *s, *d;
	ssize_t n;
	mode_t mode;
	int rc;
	if (lstat(src, &st) < 0)
		return -1;
	if (S_ISLNK(st.st_mode)) {
		if ((n = readlink(src, link, sizeof(link) - 1)) < 0)
			return -1;
		link[n] = '\0';
		if (overwrite)
			unlink(dst);
		return symlink(link, dst);
	}
	mode = (st.st_mode & 0777) ? (st.st_mode & 0777) : 0644;
	if (S_ISREG(st.st_mode))
		return overwrite ? mkd_copy_atomic(src, dst, mode, 1) :
		                   mkd_copy_file(src, dst, mode);
	if (!S_ISDIR(st.st_mode))
		return 0;
	if (mkdir(dst, (st.st_mode & 0777) ? (st.st_mode & 0777) : 0755) < 0 &&
	    (errno != EEXIST || !mkd_dir_exists(dst)))
		return -1;
	if (!(dir = opendir(src)))
		return -1;
	for (rc = 0; (e = readdir(dir));) {
		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
			continue;
		s = pathf("%s/%s", src, e->d_name);
		d = pathf("%s/%s", dst, e->d_name);
		rc = mkd_copy_tree(s, d, overwrite);
		free(s);
		free(d);
		if (rc < 0)
			break;
	}
	closedir(dir);
	return rc;
}
int
mkd_list_entries(const char *dir, struct vec *out, int dirs_only)
{
	DIR *d;
	struct dirent *ent;
	char *child;
	int ok;
	memset(out, 0, sizeof(*out));
	if (!(d = opendir(dir)))
		return -1;
	while ((ent = readdir(d))) {
		if (!strcmp(ent->d_name, ".") || !strcmp(ent->d_name, ".."))
			continue;
		if (dirs_only) {
			if (ent->d_type == DT_DIR)
				ok = 1;
			else if (ent->d_type != DT_UNKNOWN &&
			         ent->d_type != DT_LNK)
				ok = 0;
			else {
				child = pathf("%s/%s", dir, ent->d_name);
				ok = mkd_dir_exists(child);
				free(child);
			}
			if (!ok)
				continue;
		}
		vpush(out, ent->d_name);
	}
	closedir(d);
	if (out->n > 1)
		qsort(out->v, out->n, sizeof(*out->v), mkd_name_cmp);
	return 0;
}
const char *
mkd_tmpdir(char *buf, size_t cap)
{
	const char *e = getenv("TMPDIR");
	size_t n;
	if (!buf || !cap)
		return e && *e ? e : "/tmp";
	if (e && *e)
		snprintf(buf, cap, "%s", e);
	else if ((n = confstr(_CS_DARWIN_USER_TEMP_DIR, buf, cap)) <= 1 ||
	         n > cap)
		return "/tmp";
	mkd_strip_slashes(buf);
	return buf;
}
char *
mkd_mktemp(const char *dir, const char *prefix, int is_dir)
{
	char tb[PATH_MAX], *dcopy = NULL, *tmpl;
	const char *base;
	int fd;
	if (dir && *dir) {
		dcopy = copy_string(dir);
		mkd_strip_slashes(dcopy);
		base = dcopy;
	} else
		base = mkd_tmpdir(tb, sizeof(tb));
	tmpl = pathf("%s/%s.XXXXXX", strcmp(base, "/") ? base : "",
	             prefix && *prefix ? prefix : "mkd");
	free(dcopy);
	if (is_dir)
		return mkdtemp(tmpl) ? tmpl : (free(tmpl), (char *)NULL);
	if ((fd = mkstemp(tmpl)) < 0) {
		free(tmpl);
		return NULL;
	}
	close(fd);
	return tmpl;
}
char *
copy_string(const char *text)
{
	return strcpy(emalloc(strlen(text) + 1), text);
}
void
mkd_chomp(char *s)
{
	size_t n;
	if (!s)
		return;
	for (n = strlen(s); n && strchr("\r\n \t", s[n - 1]);)
		s[--n] = '\0';
}
size_t
mkd_trim_span(const char *s, size_t len, const char **out)
{
	while (len && isspace((unsigned char)*s)) {
		s++;
		len--;
	}
	while (len && isspace((unsigned char)s[len - 1]))
		len--;
	if (out)
		*out = s;
	return len;
}
void
mkd_strip_slashes(char *s)
{
	size_t n;
	if (!s)
		return;
	for (n = strlen(s); n > 1 && s[n - 1] == '/';)
		s[--n] = '\0';
}
int
mkd_parent_dir(char *path)
{
	char *s;
	if (!path || !*path)
		return 0;
	mkd_strip_slashes(path);
	if (!(s = strrchr(path, '/')))
		return 0;
	s[s == path ? 1 : 0] = '\0';
	return 1;
}
void
mkd_env_filter(struct vec *out, const char *const *drop_prefixes, size_t n)
{
	char **ep;
	size_t i;

	if (!out || !environ)
		return;
	for (ep = environ; *ep; ep++) {
		int skip = 0;
		for (i = 0; i < n; i++) {
			if (mkd_starts(*ep, drop_prefixes[i])) {
				skip = 1;
				break;
			}
		}
		if (!skip)
			vpush(out, *ep);
	}
}
void
vpush(struct vec *v, const char *s)
{
	if (v->n + 2 > v->cap)
		v->v = erealloc(v->v, (v->cap = v->cap ? v->cap * 2 : 16) *
		                              sizeof(*v->v));
	v->v[v->n] = s ? copy_string(s) : NULL;
	if (s)
		v->n++;
}
void
vpush_owned(struct vec *v, char *s)
{
	vpush(v, NULL);
	v->v[v->n++] = s;
}
void
vpushv(struct vec *v, int argc, char **argv)
{
	int i;
	for (i = 0; i < argc; i++)
		vpush(v, argv[i]);
}
void
vpushf(struct vec *v, const char *fmt, ...)
{
	va_list ap;
	char *s;
	va_start(ap, fmt);
	if (vasprintf(&s, fmt, ap) < 0)
		die("vasprintf:");
	va_end(ap);
	vpush_owned(v, s);
}
void
mkd_vpushm(struct vec *v, ...)
{
	va_list ap;
	const char *s;
	va_start(ap, v);
	while ((s = va_arg(ap, const char *)))
		vpush(v, s);
	va_end(ap);
}
int
mkd_vec_has(const struct vec *v, const char *s)
{
	size_t i;
	if (!v || !s)
		return 0;
	for (i = 0; i < v->n; i++)
		if (!strcmp(v->v[i], s))
			return 1;
	return 0;
}
void
mkd_vec_add_unique(struct vec *v, const char *s)
{
	if (s && *s && !mkd_vec_has(v, s))
		vpush(v, s);
}
char **
vargv(struct vec *v)
{
	vpush(v, NULL);
	return v->v;
}
void
vfree(struct vec *v)
{
	size_t i;
	for (i = 0; i < v->n; i++)
		free(v->v[i]);
	free(v->v);
	v->v = NULL;
	v->n = v->cap = 0;
}
void
mkd_sb_add(struct mkd_sb *b, const void *buf, size_t n)
{
	size_t cap;
	if (b->len + n + 1 > b->cap) {
		for (cap = b->cap ? b->cap : 256; cap < b->len + n + 1;
		     cap *= 2)
			;
		b->data = erealloc(b->data, cap);
		b->cap = cap;
	}
	if (n > 0)
		memcpy(b->data + b->len, buf, n);
	b->data[b->len += n] = '\0';
}
void
mkd_sb_adds(struct mkd_sb *b, const char *s)
{
	mkd_sb_add(b, s, strlen(s));
}
void
mkd_sb_addc(struct mkd_sb *b, char c)
{
	mkd_sb_add(b, &c, 1);
}
void
mkd_sb_addf(struct mkd_sb *b, const char *fmt, ...)
{
	va_list ap;
	char *s;
	int n;
	va_start(ap, fmt);
	if ((n = vasprintf(&s, fmt, ap)) < 0)
		die("vasprintf:");
	va_end(ap);
	mkd_sb_add(b, s, (size_t)n);
	free(s);
}
void
mkd_sb_free(struct mkd_sb *b)
{
	free(b->data);
	b->data = NULL;
	b->len = b->cap = 0;
}
char *
pathf(const char *fmt, ...)
{
	va_list ap;
	char *s;
	va_start(ap, fmt);
	if (vasprintf(&s, fmt, ap) < 0)
		die("vasprintf:");
	va_end(ap);
	return s;
}
char *
read_descriptor(int fd, int partial)
{
	size_t cap = 8192, n = 0;
	char *buf = emalloc(cap);
	ssize_t r;
	for (;;) {
		if (n + 1 == cap)
			buf = erealloc(buf, cap *= 2);
		r = read(fd, buf + n, cap - n - 1);
		if (r < 0) {
			if (errno == EINTR)
				continue;
			if (!partial) {
				free(buf);
				return NULL;
			}
			break;
		}
		if (!r)
			break;
		n += (size_t)r;
	}
	buf[n] = '\0';
	return buf;
}
char *
read_text(const char *path)
{
	int fd, saved;
	char *text;
	if ((fd = open(path, O_RDONLY | O_CLOEXEC)) < 0)
		return NULL;
	text = read_descriptor(fd, 0);
	saved = errno;
	close(fd);
	errno = saved;
	return text;
}
char *
mkd_read_line(const char *path, int number)
{
	FILE *file;
	char *line = NULL;
	size_t cap = 0, len;
	int i;
	if (!(file = fopen(path, "r")))
		return NULL;
	for (i = 0; i < number; i++)
		if (getline(&line, &cap, file) < 0) {
			free(line);
			line = NULL;
			break;
		}
	fclose(file);
	if (line && (len = strlen(line)) && line[len - 1] == '\n')
		line[len - 1] = '\0';
	return line;
}
int
mkd_write_all(int fd, const void *buf, size_t len)
{
	const char *p = buf;
	size_t off = 0;
	ssize_t w;
	while (off < len) {
		if ((w = write(fd, p + off, len - off)) < 0) {
			if (errno == EINTR)
				continue;
			return -1;
		}
		off += (size_t)w;
	}
	return 0;
}
int
mkd_read_all(int fd, void *buf, size_t len)
{
	char *p = buf;
	ssize_t r;
	while (len) {
		errno = 0;
		r = read(fd, p, len);
		if (r < 0 && errno == EINTR)
			continue;
		if (r <= 0)
			return -1;
		p += r;
		len -= (size_t)r;
	}
	return 0;
}
int
mkd_unix_connect(const char *path, int timeout_sec)
{
	struct sockaddr_un sa;
	struct timeval tv;
	int s, one = 1;
	if (!path || !*path || strlen(path) >= sizeof(sa.sun_path))
		return -1;
	memset(&sa, 0, sizeof(sa));
	sa.sun_family = AF_UNIX;
	strcpy(sa.sun_path, path);
	if ((s = socket(AF_UNIX, SOCK_STREAM, 0)) < 0)
		return -1;
	setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
	if (timeout_sec > 0) {
		tv.tv_sec = timeout_sec;
		tv.tv_usec = 0;
		setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
		setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	}
	while (connect(s, (struct sockaddr *)&sa, sizeof(sa)) < 0) {
		if (errno != EINTR) {
			int saved = errno;
			close(s);
			errno = saved;
			return -1;
		}
	}
	return s;
}
int
mkd_root_exec(const char *sock, int ac, char *const av[], int quiet)
{
	char cwd[PATH_MAX], buf[65536], ct[CMSG_SPACE(12)] = { 0 };
	struct iovec iv;
	struct msghdr mh;
	struct cmsghdr *cm;
	uint32_t ln = 0;
	int64_t pk = 0;
	int s, fds[3] = { 0, 1, 2 }, dn = -1, cd = 1, i;
	size_t n;
	const char *pf;
	FILE *fp;

	if (!getcwd(cwd, sizeof(cwd)))
		strcpy(cwd, "/");
	n = strlen(cwd) + 1;
	if (n > sizeof(buf))
		return -2;
	memcpy(buf, cwd, n);
	ln = (uint32_t)n;
	for (i = 0; av && (ac < 0 ? av[i] != NULL : i < ac); i++) {
		n = strlen(av[i]) + 1;
		if (ln + n > sizeof(buf))
			return -2;
		memcpy(buf + ln, av[i], n);
		ln += (uint32_t)n;
	}
	if ((s = mkd_unix_connect(sock, 0)) < 0)
		return -1;
	if (quiet) {
		dn = open("/dev/null", O_WRONLY | O_CLOEXEC);
		if (dn >= 0)
			fds[1] = dn;
	}
	iv = (struct iovec){ &ln, 4 };
	memset(&mh, 0, sizeof(mh));
	mh.msg_iov = &iv;
	mh.msg_iovlen = 1;
	mh.msg_control = ct;
	mh.msg_controllen = sizeof(ct);
	cm = CMSG_FIRSTHDR(&mh);
	cm->cmsg_level = SOL_SOCKET;
	cm->cmsg_type = SCM_RIGHTS;
	cm->cmsg_len = CMSG_LEN(12);
	memcpy(CMSG_DATA(cm), fds, 12);
	if (sendmsg(s, &mh, 0) != 4 || mkd_write_all(s, buf, ln) < 0) {
		if (dn >= 0)
			close(dn);
		close(s);
		return -1;
	}
	if (dn >= 0)
		close(dn);
	if (mkd_read_all(s, &cd, 4) < 0) {
		close(s);
		return -1;
	}
	if (!mkd_read_all(s, &pk, 8) && (pf = getenv("MKD_PEAK")) &&
	    (fp = fopen(pf, "a"))) {
		fprintf(fp, "%lld\n", (long long)pk);
		fclose(fp);
	}
	close(s);
	return cd;
}
int
mkd_write_text(const char *path, const char *text)
{
	int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0666);
	return fd < 0 ? -1 :
	                close_err(fd, mkd_write_all(fd, text, strlen(text)));
}
int
mkd_write_atomic(const char *path, const void *buf, size_t len, unsigned mode)
{
	char *tmp = pathf("%s.tmp.XXXXXX", path);
	int fd, rc, saved;
	if ((fd = mkstemp(tmp)) < 0) {
		saved = errno;
		free(tmp);
		errno = saved;
		return -1;
	}
	rc = mkd_write_all(fd, buf, len);
	if (!rc)
		rc = fchmod(fd, mode ? mode : 0644);
	rc = close_err(fd, rc);
	if (!rc && rename(tmp, path) < 0)
		rc = -1;
	saved = errno;
	if (rc < 0)
		unlink(tmp);
	free(tmp);
	errno = saved;
	return rc;
}
int
mkd_env_on(const char *name)
{
	const char *v = getenv(name);
	return v && *v;
}
int
mkd_is_live(const char *state)
{
	return state && *state && !mkd_env_on("MKD_TEST_OFFLINE");
}
int
mkd_parse_int_range(const char *s, long lo, long hi, long *out)
{
	char *end;
	long v;

	if (!s || !*s || isspace((unsigned char)*s))
		return 0;
	errno = 0;
	v = strtol(s, &end, 10);
	if (errno || end == s || *end || v < lo || v > hi)
		return 0;
	if (out)
		*out = v;
	return 1;
}
int
mkd_parse_double_range(const char *s, double lo, double hi, int gt_lo,
                       double *out)
{
	char *end;
	double v;

	if (!s || !*s || isspace((unsigned char)*s) ||
	    (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')))
		return 0;
	errno = 0;
	v = strtod(s, &end);
	if (errno || end == s || *end || !isfinite(v) ||
	    !(gt_lo ? v > lo : v >= lo) || v > hi)
		return 0;
	if (out)
		*out = v;
	return 1;
}
int
mkd_starts(const char *s, const char *prefix)
{
	return !strncmp(s, prefix, strlen(prefix));
}
int
mkd_ends(const char *s, const char *suffix, int nocase)
{
	size_t sl, fl;
	if (!s || !suffix || (sl = strlen(s)) < (fl = strlen(suffix)))
		return 0;
	return nocase ? !strcasecmp(s + sl - fl, suffix) :
	                !strcmp(s + sl - fl, suffix);
}
int
mkd_has_word(const char *list, const char *word)
{
	size_t n;
	const char *p;

	if (!list || !word || !*word || strchr(word, ' '))
		return 0;
	n = strlen(word);
	for (p = strstr(list, word); p; p = strstr(p + 1, word))
		if ((p == list || p[-1] == ' ') &&
		    (p[n] == '\0' || p[n] == ' '))
			return 1;
	return 0;
}
int
mkd_name_cmp(const void *a, const void *b)
{
	return strcmp(*(char *const *)a, *(char *const *)b);
}
/* Every process, from the kernel's table as pgrep reads it. */
struct kinfo_proc *
mkd_processes(size_t *n)
{
	int mib[3] = { CTL_KERN, KERN_PROC, KERN_PROC_ALL };
	struct kinfo_proc *list = NULL;
	size_t len = 0;
	for (;;) {
		if (sysctl(mib, 3, NULL, &len, NULL, 0))
			die("sysctl kern.proc:");
		list = erealloc(list, len += len / 8);
		if (!sysctl(mib, 3, list, &len, NULL, 0))
			break;
		if (errno != ENOMEM)
			die("sysctl kern.proc:");
	}
	*n = len / sizeof(*list);
	return list;
}
/*
 * pgrep -x NAME | head -1: the lowest PID called NAME. The kernel keeps the
 * first MAXCOMLEN characters; a longer name is confirmed with proc_name.
 */
int
mkd_find_proc_in(const struct kinfo_proc *list, size_t n, const char *name,
                 int flags, pid_t excl)
{
	char full[2 * MAXCOMLEN + 1];
	const char *comm;
	size_t i, length;
	pid_t pid, best = 0;
	uid_t uid = getuid();
	if (!list || !name || !*name)
		return 0;
	length = strlen(name);
	for (i = 0; i < n; i++) {
		pid = list[i].kp_proc.p_pid;
		comm = list[i].kp_proc.p_comm;
		if (pid <= 0 || pid == excl || (best && pid >= best))
			continue;
		if (((flags & 1) && list[i].kp_eproc.e_ucred.cr_uid != uid) ||
		    ((flags & 2) && list[i].kp_proc.p_stat == SZOMB))
			continue;
		if (length <= MAXCOMLEN ?
		            !strcmp(comm, name) :
		            (!strncmp(comm, name, MAXCOMLEN) &&
		             proc_name(pid, full, sizeof(full)) > 0 &&
		             !strcmp(full, name)))
			best = pid;
	}
	return best;
}
static int
process_named(const char *name, int flags, pid_t excl)
{
	struct kinfo_proc *list;
	size_t n;
	int best;
	if (!name || !*name)
		return 0;
	list = mkd_processes(&n);
	best = mkd_find_proc_in(list, n, name, flags, excl);
	free(list);
	return best;
}
int
mkd_process_named(const char *name)
{
	return process_named(name, 0, 0);
}
int
mkd_user_process_named(const char *name)
{
	return process_named(name, 3, 0);
}
int
mkd_proc_path(pid_t pid, char *buf, size_t cap)
{
	char tmp[PROC_PIDPATHINFO_MAXSIZE];
	char *dst = cap >= sizeof(tmp) ? buf : tmp;
	uint32_t dcap = (uint32_t)(cap >= sizeof(tmp) ? cap : sizeof(tmp));
	int len;
	if (pid <= 0 || !buf || !cap)
		return 0;
	if ((len = proc_pidpath(pid, dst, dcap)) <= 0 || (size_t)len >= cap)
		return 0;
	if (dst != buf)
		memcpy(buf, tmp, (size_t)len);
	buf[len] = '\0';
	return 1;
}
pid_t
mkd_exe_pid_in(const struct kinfo_proc *ls, size_t n, const char *path)
{
	char pb[PROC_PIDPATHINFO_MAXSIZE];
	const char *base, *slash;
	size_t i, blen;
	pid_t best = 0, cp;
	if (!ls || !n || !path || !*path)
		return 0;
	slash = strrchr(path, '/');
	base = slash && slash[1] ? slash + 1 : path;
	blen = strlen(base);
	for (i = 0; i < n; i++) {
		cp = ls[i].kp_proc.p_pid;
		if (cp <= 0 || (best && cp >= best))
			continue;
		if (blen <= MAXCOMLEN ?
		            strcmp(ls[i].kp_proc.p_comm, base) != 0 :
		            strncmp(ls[i].kp_proc.p_comm, base, MAXCOMLEN) !=
		                    0)
			continue;
		if (mkd_proc_path(cp, pb, sizeof(pb)) && !strcmp(pb, path))
			best = cp;
	}
	return best;
}
pid_t
mkd_exe_pid(const char *path)
{
	struct kinfo_proc *ls;
	size_t n = 0;
	pid_t best;
	if (!path || !*path)
		return 0;
	ls = mkd_processes(&n);
	best = mkd_exe_pid_in(ls, n, path);
	free(ls);
	return best;
}
int
mkd_root_socket(char *buf, size_t cap)
{
	const char *env;
	int n;
	if (!buf || !cap)
		return -1;
	if ((env = getenv("MKD_ROOT_SOCKET")) && *env)
		n = snprintf(buf, cap, "%s", env);
	else
		n = snprintf(buf, cap, "/var/run/makde/%d.sock", (int)getuid());
	return n > 0 && (size_t)n < cap ? 0 : -1;
}
uint64_t
mkd_now_ms(void)
{
	struct timespec ts;
	return clock_gettime(CLOCK_MONOTONIC, &ts) < 0 ?
	               0 :
	               (uint64_t)ts.tv_sec * 1000 +
	                       (uint64_t)ts.tv_nsec / 1000000;
}
static int
spawn_fd_action(posix_spawn_file_actions_t *act, int target, int spec)
{
	if (spec == MKD_FD_INHERIT || spec == target)
		return posix_spawn_file_actions_addinherit_np(act, target);
	if (spec == MKD_FD_NULL)
		return posix_spawn_file_actions_addopen(
			act, target, "/dev/null",
			target == STDIN_FILENO ? O_RDONLY : O_WRONLY, 0);
	return posix_spawn_file_actions_adddup2(act, spec, target);
}
pid_t
mkd_spawn_env(char *const argv[], char *const envp[], int in_fd, int out_fd,
               int err_fd, const char *chdir_to)
{
	posix_spawn_file_actions_t act;
	posix_spawnattr_t attr;
	pid_t pid = -1;
	int act_ok = 0, attr_ok = 0, err;
	if ((err = posix_spawn_file_actions_init(&act)))
		goto fail;
	act_ok = 1;
	err = spawn_fd_action(&act, STDIN_FILENO, in_fd);
	if (!err)
		err = spawn_fd_action(&act, STDOUT_FILENO, out_fd);
	if (!err)
		err = spawn_fd_action(&act, STDERR_FILENO, err_fd);
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
	if (!err && chdir_to && *chdir_to)
		err = posix_spawn_file_actions_addchdir_np(&act, chdir_to);
#pragma clang diagnostic pop
	if (!err && !(err = posix_spawnattr_init(&attr))) {
		attr_ok = 1;
		err = posix_spawnattr_setflags(&attr,
		                               POSIX_SPAWN_CLOEXEC_DEFAULT);
		if (!err)
			err = posix_spawnp(&pid, argv[0], &act, &attr, argv,
			                   envp ? envp : environ);
	}
fail:
	if (act_ok)
		posix_spawn_file_actions_destroy(&act);
	if (attr_ok)
		posix_spawnattr_destroy(&attr);
	return err ? (errno = err, -1) : pid;
}
pid_t
mkd_spawn(char *const argv[], int out_fd, int err_fd, const char *chdir_to)
{
	return mkd_spawn_env(argv, NULL, MKD_FD_INHERIT, out_fd, err_fd,
	                      chdir_to);
}
int
mkd_wait(pid_t pid, long *maxrss)
{
	struct rusage ru;
	int status;
	if (pid < 0)
		return -1;
	while (wait4(pid, &status, 0, maxrss ? &ru : NULL) < 0)
		if (errno != EINTR)
			return -1;
	if (maxrss)
		*maxrss = ru.ru_maxrss;
	return WIFEXITED(status) ? WEXITSTATUS(status) :
	                           128 + WTERMSIG(status);
}
int
mkd_run(char *const argv[], int out_fd, int err_fd)
{
	pid_t pid = mkd_spawn(argv, out_fd, err_fd, NULL);
	return pid < 0 ? 127 : mkd_wait(pid, NULL);
}
int
mkd_capture(char *const argv[], int merge_err, int null_err, char **out)
{
	int fd[2], rc;
	pid_t pid;
	*out = NULL;
	if (pipe(fd) < 0)
		return 1;
	if (fcntl(fd[0], F_SETFD, FD_CLOEXEC) < 0 ||
	    fcntl(fd[1], F_SETFD, FD_CLOEXEC) < 0) {
		close(fd[0]);
		close(fd[1]);
		return 1;
	}
	pid = mkd_spawn(argv, fd[1],
	                 merge_err ? fd[1] :
	                 null_err  ? MKD_FD_NULL :
	                             MKD_FD_INHERIT,
	                 NULL);
	close(fd[1]);
	if (pid < 0) {
		close(fd[0]);
		return 127;
	}
	*out = read_descriptor(fd[0], 1);
	close(fd[0]);
	return (rc = mkd_wait(pid, NULL)) < 0 ? 1 : rc;
}
int
mkd_exit_wait(pid_t pid, int timeout_ms)
{
	struct kevent change, event;
	struct timespec limit, *tp = NULL;
	uint64_t deadline = 0, now, left;
	int q, n;
	if (pid <= 0)
		return 1;
	if ((q = kqueue()) < 0)
		return -1;
	EV_SET(&change, (uintptr_t)pid, EVFILT_PROC, EV_ADD | EV_ONESHOT,
	       NOTE_EXIT, 0, NULL);
	if (kevent(q, &change, 1, NULL, 0, NULL) < 0)
		return n = errno == ESRCH ? 1 : -1, close(q), n;
	if (timeout_ms >= 0)
		deadline = mkd_now_ms() + (uint64_t)timeout_ms;
	for (;;) {
		if (timeout_ms >= 0) {
			now = mkd_now_ms();
			left = deadline > now ? deadline - now : 0;
			limit.tv_sec = (time_t)(left / 1000);
			limit.tv_nsec = (long)((left % 1000) * 1000000L);
			tp = &limit;
		}
		if ((n = kevent(q, NULL, 0, &event, 1, tp)) >= 0)
			break;
		if (errno != EINTR) {
			close(q);
			return -1;
		}
	}
	close(q);
	return n > 0;
}
void
mkd_wait_file(const char *path, int timeout_ms)
{
	char dir[PATH_MAX];
	const char *sl;
	int dfd, kq;
	uint64_t end;

	if (!path || !*path || timeout_ms <= 0 || !access(path, F_OK))
		return;
	sl = strrchr(path, '/');
	snprintf(dir, sizeof(dir), "%.*s",
	         sl ? (sl == path ? 1 : (int)(sl - path)) : 1,
	         sl ? path : ".");
	if ((dfd = open(dir, O_EVTONLY | O_CLOEXEC)) < 0)
		return;
	if ((kq = kqueue()) >= 0) {
		struct kevent ev;
		EV_SET(&ev, (uintptr_t)dfd, EVFILT_VNODE, EV_ADD | EV_CLEAR,
		       NOTE_WRITE, 0, NULL);
		if (kevent(kq, &ev, 1, NULL, 0, NULL) == 0) {
			end = mkd_now_ms() + (uint64_t)timeout_ms;
			while (access(path, F_OK) != 0) {
				uint64_t now = mkd_now_ms();
				struct timespec ts;
				if (now >= end)
					break;
				ts.tv_sec = (time_t)((end - now) / 1000);
				ts.tv_nsec =
					(long)(((end - now) % 1000) * 1000000);
				if (kevent(kq, NULL, 0, &ev, 1, &ts) < 0 &&
				    errno != EINTR)
					break;
			}
		}
		close(kq);
	}
	close(dfd);
}
struct pw_ctx {
	dispatch_semaphore_t sem;
	int active, refs;
};
static pthread_mutex_t pw_lock = PTHREAD_MUTEX_INITIALIZER;
static void
pw_release(void *p)
{
	struct pw_ctx *c = p;
	if (__atomic_sub_fetch(&c->refs, 1, __ATOMIC_ACQ_REL) == 0) {
		if (c->sem)
			dispatch_release(c->sem);
		free(c);
	}
}
static void
pw_sig_f(void *p)
{
	struct pw_ctx *w = p;
	pthread_mutex_lock(&pw_lock);
	if (w->active && w->sem)
		dispatch_semaphore_signal(w->sem);
	pthread_mutex_unlock(&pw_lock);
}
static dispatch_source_t
pw_src(dispatch_source_type_t ty, uintptr_t h, uintptr_t mask,
       dispatch_queue_t q, struct pw_ctx *w, dispatch_function_t fn)
{
	dispatch_source_t ds = dispatch_source_create(ty, h, mask, q);
	if (!ds)
		return NULL;
	__atomic_add_fetch(&w->refs, 1, __ATOMIC_RELAXED);
	dispatch_set_context(ds, w);
	dispatch_source_set_event_handler_f(ds, fn);
	dispatch_source_set_cancel_handler_f(ds, pw_release);
	dispatch_resume(ds);
	return ds;
}
pid_t
mkd_wait_proc_launch(const char *name, pid_t exclude_pid, int timeout_ms,
                     pid_t (*find_fn)(const char *, void *), void *ctx)
{
	dispatch_queue_t q;
	dispatch_source_t ds_p = NULL;
	struct pw_ctx *w;
	uint64_t end, now, delay = 10, step;
	pid_t p;
	p = find_fn ? find_fn(name, ctx) : process_named(name, 2, exclude_pid);
	if (p > 0 || timeout_ms <= 0)
		return p > 0 ? p : 0;
	end = mkd_now_ms() + (uint64_t)timeout_ms;
	if (exclude_pid <= 0 || (kill(exclude_pid, 0) < 0 && errno == ESRCH)) {
		while ((p = find_fn ? find_fn(name, ctx) :
		                      process_named(name, 2, exclude_pid)) <=
		               0 &&
		       (now = mkd_now_ms()) < end) {
			struct timespec ts;
			step = end - now;
			if (step > delay)
				step = delay;
			ts.tv_sec = (time_t)(step / 1000);
			ts.tv_nsec = (long)((step % 1000) * 1000000);
			nanosleep(&ts, NULL);
			if (delay < 25)
				delay += 5;
		}
		return p > 0 ? p : 0;
	}
	if (!(w = calloc(1, sizeof(*w))))
		return 0;
	w->refs = 1;
	if (!(w->sem = dispatch_semaphore_create(0))) {
		free(w);
		return 0;
	}
	w->active = 1;
	q = dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0);
	ds_p = pw_src(DISPATCH_SOURCE_TYPE_PROC, (uintptr_t)exclude_pid,
	              DISPATCH_PROC_EXIT, q, w, pw_sig_f);
	while ((p = find_fn ? find_fn(name, ctx) :
	                      process_named(name, 2, exclude_pid)) <= 0 &&
	       (now = mkd_now_ms()) < end) {
		step = end - now;
		if (step > delay)
			step = delay;
		dispatch_semaphore_wait(
			w->sem, dispatch_time(DISPATCH_TIME_NOW,
			                      (int64_t)step * 1000000LL));
		if (delay < 25)
			delay += 5;
	}
	pthread_mutex_lock(&pw_lock);
	w->active = 0;
	pthread_mutex_unlock(&pw_lock);
	if (ds_p) {
		dispatch_source_cancel(ds_p);
		dispatch_release(ds_p);
	}
	return pw_release(w), p > 0 ? p : 0;
}
void
mkd_remove_tree(const char *path, int strict)
{
	struct stat st;
	DIR *directory;
	struct dirent *entry;
	char *child;
	int result;
	if (lstat(path, &st) < 0) {
		if (strict && errno != ENOENT)
			die("%s:", path);
		return;
	}
	if (S_ISDIR(st.st_mode)) {
		if (!(directory = opendir(path)) && strict)
			die("%s:", path);
		while (directory && (entry = readdir(directory))) {
			if (!strcmp(entry->d_name, ".") ||
			    !strcmp(entry->d_name, ".."))
				continue;
			child = pathf("%s/%s", path, entry->d_name);
			mkd_remove_tree(child, strict);
			free(child);
		}
		if (directory)
			closedir(directory);
		result = rmdir(path);
	} else
		result = unlink(path);
	if (strict && result < 0 && errno != ENOENT)
		die("%s:", path);
}
int
mkd_mkdir_p(const char *path)
{
	char *copy, *slash;
	struct stat st;
	int rc = 0;
	if (!path || !*path) {
		errno = EINVAL;
		return -1;
	}
	if (!stat(path, &st))
		return S_ISDIR(st.st_mode) ? 0 : (errno = ENOTDIR, -1);
	copy = copy_string(path);
	if ((slash = strrchr(copy, '/')) && slash != copy) {
		*slash = '\0';
		rc = mkd_mkdir_p(copy);
	}
	free(copy);
	if (rc < 0)
		return -1;
	return mkdir(path, 0777) < 0 &&
	                       (errno != EEXIST || !mkd_dir_exists(path)) ?
	               -1 :
	               0;
}
void
mkdir_p(const char *path)
{
	if (mkd_mkdir_p(path) < 0)
		die("%s:", path);
}
