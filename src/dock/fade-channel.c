#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <notify.h>
#include <pthread.h>
#include <pwd.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "fade-channel.h"
#define MK(d) (mkdir(d, 0700) && errno != EEXIST)
void
mkd_fade_channel_name(char *n, size_t z)
{
	snprintf(n, z, "user.%u.org.makde.panel.fade", getuid());
}
static pthread_once_t dir_once = PTHREAD_ONCE_INIT;
static char def_dir[PATH_MAX];
static void
init_def_dir(void)
{
	struct passwd ent, *u = NULL;
	char b[16384];
	if (getpwuid_r(getuid(), &ent, b, sizeof(b), &u) || !u || !u->pw_dir ||
	    u->pw_dir[0] != '/')
		return;
	if ((size_t)snprintf(def_dir, sizeof(def_dir),
	                     "%s/Library/Application Support/"
	                     "com.apple.windowmanager/makde",
	                     u->pw_dir) >= sizeof(def_dir))
		def_dir[0] = '\0';
}
static int
fade_dir(char *d, size_t z)
{
	const char *ov = getenv("MKD_PANEL_FADE_DIR");
	if (ov && *ov)
		return (size_t)snprintf(d, z, "%s", ov) < z;
	pthread_once(&dir_once, init_def_dir);
	return def_dir[0] && (size_t)snprintf(d, z, "%s", def_dir) < z;
}
int
mkd_fade_channel_path(char *p, size_t z, const char *leaf)
{
	char d[PATH_MAX];
	return leaf && *leaf && fade_dir(d, sizeof(d)) &&
	       (size_t)snprintf(p, z, "%s/%s", d, leaf) < z;
}
static int
write_atomic(const char *leaf, const char *data, size_t len)
{
	static unsigned long seq;
	char d[PATH_MAX], p[PATH_MAX], t[PATH_MAX], par[PATH_MAX], *sl;
	unsigned long id;
	size_t w = 0;
	int fd;
	if (!fade_dir(d, sizeof(d)))
		return 0;
	if (MK(d)) {
		if (errno != ENOENT || getenv("MKD_PANEL_FADE_DIR") ||
		    (size_t)snprintf(par, sizeof(par), "%s", d) >=
		            sizeof(par) ||
		    !(sl = strrchr(par, '/')))
			return 0;
		if (*sl = 0, MK(par) || MK(d))
			return 0;
	}
	id = __atomic_add_fetch(&seq, 1, __ATOMIC_RELAXED);
	if ((size_t)snprintf(p, sizeof(p), "%s/%s", d, leaf) >= sizeof(p) ||
	    (size_t)snprintf(t, sizeof(t), "%s.%d.%lu.tmp", p, (int)getpid(),
	                     id) >= sizeof(t) ||
	    (fd = open(t, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600)) < 0)
		return 0;
	while (w < len) {
		ssize_t n = write(fd, data + w, len - w);
		if (n < 0 && errno == EINTR)
			continue;
		if (n < 0) {
			close(fd);
			unlink(t);
			return 0;
		}
		w += (size_t)n;
	}
	return close(fd) || rename(t, p) ? (unlink(t), 0) : 1;
}
int
mkd_fade_channel_publish(const char *d, size_t l)
{
	char nm[128];
	if (!write_atomic("panel-fade.txt", d ? d : "", d ? l : 0))
		return 0;
	mkd_fade_channel_name(nm, 128);
	return !notify_post(nm);
}
int
mkd_fade_channel_read(char *buf, size_t z, size_t *len)
{
	char p[PATH_MAX];
	size_t tot = 0;
	int fd;
	if (len)
		*len = 0;
	if (!buf || !z ||
	    !mkd_fade_channel_path(p, sizeof(p), "panel-fade.txt") ||
	    (fd = open(p, O_RDONLY)) < 0)
		return 0;
	while (tot + 1 < z) {
		ssize_t n = read(fd, buf + tot, z - 1 - tot);
		if (n < 0 && errno == EINTR)
			continue;
		if (n < 0) {
			close(fd);
			return 0;
		}
		if (!n)
			break;
		tot += (size_t)n;
	}
	close(fd);
	buf[tot] = 0;
	(len ? (*len = tot) : 0);
	return 1;
}
int
mkd_fade_channel_write_status(const char *t)
{
	return t && write_atomic("panel-fade.status", t, strlen(t));
}
