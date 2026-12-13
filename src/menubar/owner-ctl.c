#include <ApplicationServices/ApplicationServices.h>
#include <CommonCrypto/CommonDigest.h>
#include <CoreFoundation/CoreFoundation.h>
#include <dirent.h>
#include <dispatch/dispatch.h>
#include <errno.h>
#include <fcntl.h>
#include <libgen.h>
#include <libproc.h>
#include <limits.h>
#include <mach/mach.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <servers/bootstrap.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/event.h>
#include <sys/proc.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../asset-path.h"
#include "../cache-publish.h"
#include "../digest.h"
#include "../inject/task-port.h"
#include "../objc.h"
#include "../process.h"
#include "../util.h"
#include "owner-ctl.h"

struct mak4_owner_member {
	int pid, present;
};
struct tgt {
	pid_t pid;
	char *nm, *rep;
	int ok;
};
extern char *sandbox_extension_issue_file(const char *, const char *,
                                          unsigned);
char *argv0 = "mak4";
#define FAIL(...) return ferr(err, ec, __VA_ARGS__)
#define RDAT(p) MSG1(id, CLS("NSData"), "dataWithContentsOfFile:", id, STR(p))
#define DP(d) MSG(const void *, (d), "bytes")
#define DL(d) MSG(unsigned long, (d), "length")
#define VMF(p, n) \
        vm_deallocate(mach_task_self(), (vm_address_t)(p), (n) * sizeof(*(p)))
#define DE(p) mach_port_deallocate(mach_task_self(), (p))
#define SH(p, n) CC_SHA256_Update(&fp, (p), (CC_LONG)(n))
#define GQ dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0)
#define SOK(b, c, ...) (snprintf((b), (c), __VA_ARGS__) < (int)(c))
#define CFR(p) ((p) ? (CFRelease(p), 0) : 0)

static int
ferr(char *e, size_t n, const char *fmt, ...)
{
	va_list ap;
	if (e && n)
		va_start(ap, fmt), vsnprintf(e, n, fmt, ap), va_end(ap);
	return -1;
}

static int
cpat(const char *s, const char *d, unsigned m)
{
	char *t = pathf("%s.tmp.%d", d, (int)getpid());
	int r = mak4_copy_file(s, t, m) || rename(t, d);
	return r ? (unlink(t), free(t), -1) : (free(t), 0);
}

dispatch_queue_t
mak4_owner_workq(const char *nm)
{
	return dispatch_queue_create(
		nm, dispatch_queue_attr_make_with_qos_class(
			    DISPATCH_QUEUE_SERIAL, QOS_CLASS_UTILITY, 0));
}

int
mak4_owner_stage_dylib(const char *rt, const char *sub, const char *lib,
                       const char *pfx, char *sd, size_t sc, char *so,
                       size_t soc, char *dst, size_t dc, char *st, size_t stc,
                       char *err, size_t ec)
{
	char src[PATH_MAX], hex[65], sb[256], tb[PATH_MAX];
	const char *tmp = mak4_tmpdir(tb, sizeof(tb));
	if (!SOK(sd, sc, "%s/mak4/%s", tmp, sub))
		FAIL("cannot create state directory");
	mkdir_p(sd);
	if (!SOK(src, sizeof(src), "%s/build/%s.dylib", rt, lib) ||
	    mak4_file_digest(src, MAK4_SHA256, hex))
		FAIL("%s.dylib is missing; run make", lib);
	if ((so && soc && !SOK(so, soc, "%s", src)) ||
	    !SOK(sb, sizeof(sb), "%s-%s", pfx, hex) ||
	    (st && stc && !SOK(st, stc, "%s", sb)) ||
	    !SOK(dst, dc, "%s/%s.dylib", sd, sb))
		FAIL("runtime path too long");
	if (!mak4_stat_is(dst, S_IFREG) && cpat(src, dst, 0755))
		FAIL("cannot stage %s: %s", dst, strerror(errno));
	return 0;
}

char *
mak4_owner_sandbox_read(const char *p, char *err, size_t ec)
{
	char *t = sandbox_extension_issue_file("com.apple.app-sandbox.read", p,
	                                       0);
	return t ? t :
	           (ferr(err, ec, "cannot issue sandbox read extension"),
	            (char *)NULL);
}

const char *
mak4_owner_app_name(id app)
{
	const char *s = mak4_cstr(MID(app, "localizedName"));
	return s ? s : "App";
}

unsigned
mak4_owner_run_apps(int (*elig)(id), const char *const *ns, size_t nn,
                    int (^fn)(pid_t, const char *, char **), size_t *cnt,
                    char **rep)
{
	id apps = MID(mak4_ws(), "runningApplications"), a;
	unsigned long i, tot = mak4_count(apps);
	struct tgt *v = tot ? ecalloc(tot, sizeof(*v)) : NULL;
	struct mak4_sb sb = { 0 };
	size_t n = 0, j;
	unsigned fail = 0;
	for (i = 0; i < tot; i++) {
		const char *ln, *ex;
		int m = !nn;
		if (!elig(a = mak4_at(apps, i)))
			continue;
		ln = mak4_owner_app_name(a);
		ex = mak4_cstr(
			MID(MID(a, "executableURL"), "lastPathComponent"));
		for (j = 0; !m && j < nn; j++)
			m = !strcmp(ln, ns[j]) || (ex && !strcmp(ex, ns[j]));
		if (m)
			v[n].pid = MSG(pid_t, a, "processIdentifier"),
			v[n++].nm = copy_string(ln);
	}
	if (cnt)
		*cnt = n;
	if (n == 1) {
		void *p = objc_autoreleasePoolPush();
		v[0].ok = fn(v[0].pid, v[0].nm, &v[0].rep);
		objc_autoreleasePoolPop(p);
	} else if (n > 1) {
		__block size_t next = 0;
		dispatch_apply(2, GQ, ^(size_t w) {
		  size_t k;
		  (void)w;
		  while ((k = __atomic_fetch_add(&next, 1, __ATOMIC_RELAXED)) <
			 n) {
			  void *p = objc_autoreleasePoolPush();
			  v[k].ok = fn(v[k].pid, v[k].nm, &v[k].rep);
			  objc_autoreleasePoolPop(p);
		  }
		});
	}
	for (j = 0; j < n; j++) {
		fail += !v[j].ok;
		if (v[j].rep)
			rep ? (void)mak4_sb_adds(&sb, v[j].rep) :
			      (void)fputs(v[j].rep, v[j].ok ? stdout : stderr),
				free(v[j].rep);
		free(v[j].nm);
	}
	return free(v),
	       rep ? (*rep = sb.data, fail) : (n ? fflush(stdout) : 0, fail);
}

int
mak4_owner_wait_exit(int pid)
{
	struct kevent chg, ev;
	struct timespec to = { 1, 0 };
	int q = kqueue(), r, e;
	if (q < 0)
		return 0;
	EV_SET(&chg, pid, EVFILT_PROC, EV_ADD | EV_ONESHOT, NOTE_EXIT, 0,
	       NULL);
	r = kevent(q, &chg, 1, &ev, 1, &to), e = errno, close(q);
	return r < 0 ? e == ESRCH :
	               r == 1 && ((ev.flags & EV_ERROR) ?
	                                  ev.data == ESRCH :
	                                  (ev.fflags & NOTE_EXIT) != 0);
}

int
mak4_owner_write(const char *d, const struct mak4_owner *o, const char *lib)
{
	char p[PATH_MAX], b[PATH_MAX + 64];
	int n;
	if (!d || !*d || !o || o->pid <= 0 || !o->birth || !lib || !*lib ||
	    strchr(lib, '\n') || strchr(lib, '\r'))
		return (errno = EINVAL), -1;
	if (strlen(lib) >= PATH_MAX ||
	    !SOK(p, sizeof(p), "%s/%d.loaded", d, o->pid))
		return (errno = ENAMETOOLONG), -1;
	n = snprintf(b, sizeof(b), "%llu.%llu\n%s\n",
	             (unsigned long long)(o->birth / 1000000),
	             (unsigned long long)(o->birth % 1000000), lib);
	return n < 0 || (size_t)n >= sizeof(b) ?
	               ((errno = ENAMETOOLONG), -1) :
	               mak4_write_atomic(p, b, (size_t)n, 0644);
}

int
mak4_owner_read(const char *d, const char *nm, int pid, struct mak4_owner *o)
{
	char p[PATH_MAX], r[128], ln[PATH_MAX + 2], *e;
	unsigned long long s, u;
	uint64_t b;
	FILE *fp;
	int ok;
	size_t dl, nl, l;
	const char *bs;
	o->pid = pid, o->state = MAK4_OWNER_INVALID, o->runtime[0] = '\0';
	if (!(o->birth = mak4_process_birth(pid, 1)))
		return (!kill(pid, 0) || errno == ESRCH) ?
		               (o->state = MAK4_OWNER_EXITED) :
		               o->state;
	if (!SOK(p, sizeof(p), "%s/%d.loaded", d, pid))
		return o->state;
	if (!(fp = fopen(p, "r")))
		return errno == ENOENT ? (o->state = MAK4_OWNER_UNRECORDED) :
		                         o->state;
	ok = fgets(r, sizeof(r), fp) != NULL;
	if (!ok || !fgets(ln, sizeof(ln), fp))
		ln[0] = '\0';
	if (fclose(fp) || !ok || !strchr(r, '\n') || r[0] < '0' || r[0] > '9')
		return o->state;
	errno = 0, s = strtoull(r, &e, 10);
	if (errno || *e++ != '.' || *e < '0' || *e > '9')
		return o->state;
	u = strtoull(e, &e, 10);
	if (errno || strcmp(e, "\n") || u >= 1000000 ||
	    s > (UINT64_MAX - u) / 1000000 || !(b = s * 1000000 + u))
		return o->state;
	o->state = b == o->birth ? MAK4_OWNER_LOADED : MAK4_OWNER_STALE;
	if (o->state == MAK4_OWNER_LOADED) {
		dl = strlen(d), nl = strlen(nm), l = strcspn(ln, "\n");
		bs = ln + dl + 1;
		if (l < sizeof(o->runtime) && l > dl + 1 &&
		    !strncmp(ln, d, dl) && ln[dl] == '/' &&
		    !memchr(bs, '/', l - dl - 1) && !strncmp(bs, nm, nl) &&
		    bs[nl] == '-') {
			memcpy(o->runtime, ln, l), o->runtime[l] = '\0';
			if (!mak4_stat_is(o->runtime, S_IFREG))
				o->runtime[0] = '\0';
		}
	}
	return o->state;
}

static CFTypeRef
axat(AXUIElementRef el, CFStringRef a, CFTypeID t)
{
	CFTypeRef v = NULL;
	if (AXUIElementCopyAttributeValue(el, a, &v) != kAXErrorSuccess || !v)
		return NULL;
	return CFGetTypeID(v) == t ? v : (CFRelease(v), (CFTypeRef)NULL);
}

enum mak4_owner_verdict
mak4_owner_unsent(struct mak4_owner *o, const char *cmd, int unl, int ax)
{
	AXUIElementRef app;
	CFTypeRef bar, kd = NULL, t;
	CFIndex i, n;
	int un, fd = 0;
	if (o->state == MAK4_OWNER_EXITED)
		return MAK4_OWNER_GONE;
	un = o->state == MAK4_OWNER_UNRECORDED ||
	     o->state == MAK4_OWNER_STALE || o->state == MAK4_OWNER_ACCESSIBLE;
	if (!strcmp(cmd, "restore"))
		return un || unl ? MAK4_OWNER_NATIVE : MAK4_OWNER_FAIL;
	if (strcmp(cmd, "set") || !ax || !un)
		return MAK4_OWNER_FAIL;
	if (o->state != MAK4_OWNER_ACCESSIBLE) {
		app = AXUIElementCreateApplication(o->pid);
		AXUIElementSetMessagingTimeout(app, .5);
		if ((bar = axat(app, kAXMenuBarAttribute,
		                AXUIElementGetTypeID())))
			AXUIElementSetMessagingTimeout((AXUIElementRef)bar,
			                               .5),
				kd = axat((AXUIElementRef)bar,
				          kAXChildrenAttribute,
				          CFArrayGetTypeID());
		for (i = 0, n = kd ? CFArrayGetCount(kd) : 0; i < n && !fd;
		     i++)
			t = axat((AXUIElementRef)CFArrayGetValueAtIndex(kd, i),
			         kAXTitleAttribute, CFStringGetTypeID()),
			fd = t && CFStringGetLength(t) &&
			     !CFEqual(t, CFSTR("Apple")),
			CFR(t);
		CFR(kd), CFR(bar), CFRelease(app);
		if (fd)
			o->state = MAK4_OWNER_ACCESSIBLE;
	}
	return o->state == MAK4_OWNER_ACCESSIBLE ? MAK4_OWNER_AX :
	                                           MAK4_OWNER_FAIL;
}

void
mak4_owner_set_begin(struct mak4_owner_set *s)
{
	size_t i;
	for (i = 0; i < s->count; i++)
		s->members[i].present = 0;
}

int
mak4_owner_set_seen(struct mak4_owner_set *s, int pid)
{
	size_t i;
	for (i = 0; i < s->count; i++)
		if (s->members[i].pid == pid)
			return (s->members[i].present = 1), 0;
	if (s->count == s->capacity)
		s->capacity = s->capacity ? s->capacity * 2 : 16,
		s->members = erealloc(s->members,
		                      s->capacity * sizeof(*s->members));
	return (s->members[s->count++] = (struct mak4_owner_member){ pid, 1 }),
	       1;
}

int
mak4_owner_set_remove(struct mak4_owner_set *s, int pid)
{
	size_t i;
	for (i = 0; i < s->count; i++)
		if (s->members[i].pid == pid)
			return (s->members[i] = s->members[--s->count]), 1;
	return 0;
}

void
mak4_owner_set_end(struct mak4_owner_set *s, void (^ex)(int))
{
	size_t i, n = 0;
	for (i = 0; i < s->count; i++)
		if (s->members[i].present)
			s->members[n++] = s->members[i];
		else if (ex)
			ex(s->members[i].pid);
	s->count = n;
}

int
mak4_owner_batch(int ac, const char *const *av, int (^fn)(int))
{
	int *ps, *rs, i, j, fl = 0;
	long v;
	if (ac <= 0 || !av || !fn)
		return -1;
	ps = ecalloc((size_t)ac, sizeof(*ps)),
	rs = ecalloc((size_t)ac, sizeof(*rs));
	for (i = 0; i < ac; i++) {
		if (!av[i] || !*av[i] ||
		    strspn(av[i], "0123456789") != strlen(av[i]))
			goto bad;
		errno = 0, v = strtol(av[i], NULL, 10);
		if (errno || v <= 0 || v > INT_MAX)
			goto bad;
		ps[i] = (int)v;
		for (j = 0; j < i; j++)
			if (ps[j] == ps[i])
				goto bad;
	}
	if (ac == 1) {
		rs[0] = !fn(ps[0]);
	} else {
		__block size_t next = 0;
		dispatch_apply(2, GQ, ^(size_t w) {
		  size_t k;
		  (void)w;
		  while ((k = __atomic_fetch_add(&next, 1, __ATOMIC_RELAXED)) <
			 (size_t)ac)
			  rs[k] = !fn(ps[k]);
		});
	}
	for (i = 0; i < ac; i++)
		fl += rs[i];
	return free(rs), free(ps), fl;
bad:
	return free(rs), free(ps), -1;
}

static kern_return_t
ptab(task_t t, ipc_info_name_array_t *na, mach_msg_type_number_t *nc)
{
	ipc_info_space_t info;
	ipc_info_tree_name_array_t tr;
	mach_msg_type_number_t tc;
	kern_return_t kr = mach_port_space_info(t, &info, na, nc, &tr, &tc);
	return kr == KERN_SUCCESS && tc ? (VMF(tr, tc), kr) : kr;
}

static kern_return_t
fright(task_t t, mach_port_t h, int add, mach_port_t *rem)
{
	ipc_info_name_array_t nm;
	mach_msg_type_number_t nc, i;
	mach_msg_type_name_t dp;
	mach_port_t ext;
	natural_t obj = 0;
	kern_return_t kr;
	if ((kr = ptab(mach_task_self(), &nm, &nc)) != KERN_SUCCESS)
		return kr;
	for (i = 0; i < nc && !obj; i++)
		if (nm[i].iin_name == h &&
		    (nm[i].iin_type & MACH_PORT_TYPE_SEND))
			obj = nm[i].iin_object;
	VMF(nm, nc);
	if (!obj || (kr = ptab(t, &nm, &nc)) != KERN_SUCCESS)
		return obj ? kr : KERN_INVALID_NAME;
	kr = KERN_INVALID_NAME;
	for (i = 0; i < nc && kr != KERN_SUCCESS; i++) {
		if (!(nm[i].iin_type & MACH_PORT_TYPE_SEND) ||
		    nm[i].iin_object != obj ||
		    mach_port_extract_right(t, nm[i].iin_name,
		                            MACH_MSG_TYPE_COPY_SEND, &ext,
		                            &dp) != KERN_SUCCESS)
			continue;
		if (ext == h && dp == MACH_MSG_TYPE_PORT_SEND) {
			kr = add ? mach_port_mod_refs(t, nm[i].iin_name,
			                              MACH_PORT_RIGHT_SEND,
			                              1) :
			           KERN_SUCCESS;
			if (kr == KERN_SUCCESS && rem)
				*rem = nm[i].iin_name;
		}
		DE(ext);
	}
	return VMF(nm, nc), kr;
}

int
mak4_status_has_host_right(pid_t pid, const char *svc)
{
	mach_port_t h = MACH_PORT_NULL, t = MACH_PORT_NULL;
	kern_return_t kr;
	int fd = 0;
	if (pid <= 0 || pid == getpid())
		return 0;
	if ((kr = bootstrap_look_up(bootstrap_port, svc, &h)) != KERN_SUCCESS)
		return kr == BOOTSTRAP_UNKNOWN_SERVICE ? -1 : 0;
	if (mak4_task_for_pid(pid, &t) == KERN_SUCCESS)
		fd = fright(t, h, 0, NULL) == KERN_SUCCESS, DE(t);
	return DE(h), fd;
}

kern_return_t
mak4_status_offer(pid_t pid, const char *svc,
                  int (^bind)(mach_port_t, mach_port_t, int *))
{
	mach_port_t t = MACH_PORT_NULL, h = MACH_PORT_NULL, rem, ext;
	mach_msg_type_name_t ty;
	kern_return_t kr;
	unsigned i;
	int bd, ow = 0;
	if (!bind || pid <= 0)
		return KERN_INVALID_ARGUMENT;
	if ((kr = bootstrap_look_up(bootstrap_port, svc, &h)) != KERN_SUCCESS)
		return kr;
	if ((kr = mak4_task_for_pid(pid, &t)) != KERN_SUCCESS)
		goto done;
	for (i = 0; i < 128; i++) {
		if ((kr = mach_port_allocate(t, MACH_PORT_RIGHT_DEAD_NAME,
		                             &rem)) != KERN_SUCCESS)
			break;
		mach_port_deallocate(t, rem);
		kr = mach_port_insert_right(t, rem, h,
		                            MACH_MSG_TYPE_COPY_SEND);
		if (kr == KERN_RIGHT_EXISTS) {
			kr = pid == getpid() ?
			             mach_port_mod_refs(t, rem = h,
			                                MACH_PORT_RIGHT_SEND,
			                                1) :
			             fright(t, h, 1, &rem);
			break;
		}
		if (kr != KERN_NAME_EXISTS)
			break;
	}
	if (kr != KERN_SUCCESS)
		goto done;
	bd = bind(rem, t, &ow), kr = bd > 0 ? KERN_SUCCESS : KERN_FAILURE;
	if (!ow && bd >= 0 &&
	    mach_port_extract_right(t, rem, MACH_MSG_TYPE_COPY_SEND, &ext,
	                            &ty) == KERN_SUCCESS) {
		if (ext == h && ty == MACH_MSG_TYPE_PORT_SEND)
			mach_port_deallocate(t, rem);
		DE(ext);
	}
done:
	if (MACH_PORT_VALID(t))
		DE(t);
	return DE(h), kr;
}

static int
pfilt(const struct dirent *e)
{
	const char *d = strrchr(e->d_name, '.');
	return !strcmp(e->d_name, "pieces.tsv") || (d && !strcmp(d, ".png"));
}

static int
read_chunk(int fd, unsigned char *buf, size_t cap, ssize_t *out)
{
	ssize_t n;
	do {
		n = read(fd, buf, cap);
	} while (n < 0 && errno == EINTR);
	return *out = n, n < 0 ? -1 : 0;
}

static int
stream_hash(CC_SHA256_CTX *fp, const char *path, const char *rel, int *hm)
{
	unsigned char buf[16384];
	struct stat st;
	uint64_t ul;
	ssize_t n;
	int fd = open(path, O_RDONLY);
	if (fd < 0)
		return -1;
	if (fstat(fd, &st) || !S_ISREG(st.st_mode))
		return close(fd), -1;
	*hm |= !strcmp(rel, "pieces.tsv");
	ul = strlen(rel), CC_SHA256_Update(fp, &ul, 8),
	CC_SHA256_Update(fp, rel, (CC_LONG)ul);
	ul = (uint64_t)st.st_size, CC_SHA256_Update(fp, &ul, 8);
	while (!read_chunk(fd, buf, sizeof(buf), &n) && n > 0)
		CC_SHA256_Update(fp, buf, (CC_LONG)n);
	return close(fd), n < 0 ? -1 : 0;
}

static int
same_file(const char *a, const char *b)
{
	unsigned char ba[8192], bb[8192];
	struct stat sa, sb;
	size_t off, want;
	ssize_t na, nb;
	int fa = open(a, O_RDONLY), fb = -1, eq = 0;
	if (fa < 0)
		return 0;
	if ((fb = open(b, O_RDONLY)) < 0 || fstat(fa, &sa) || fstat(fb, &sb) ||
	    !S_ISREG(sa.st_mode) || !S_ISREG(sb.st_mode) ||
	    sa.st_size != sb.st_size)
		goto out;
	while (!read_chunk(fa, ba, sizeof(ba), &na) && na > 0) {
		for (off = 0; off < (size_t)na; off += (size_t)nb) {
			want = (size_t)na - off;
			if (read_chunk(fb, bb, want, &nb) || nb <= 0)
				goto out;
			if (memcmp(ba + off, bb, (size_t)nb))
				goto out;
		}
	}
	if (!na && !read_chunk(fb, bb, 1, &nb) && nb == 0)
		eq = 1;
out:
	return fb >= 0 ? close(fb) : 0, close(fa), eq;
}

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
static int
cpanel(const char *rt, const char *slib, const char *od, id cfg, char *out,
       size_t oc, char *err, size_t ec)
{
	static const char *const ds[3] = { NULL, "solid", "menu" };
	char leg[PATH_MAX], dir[PATH_MAX], tmp[PATH_MAX], hex[65];
	char *stg = NULL, *p, *c;
	id ks = mak4_arr();
	struct dirent **nl;
	CC_SHA256_CTX fp;
	unsigned char dig[CC_SHA256_DIGEST_LENGTH];
	unsigned long i, n;
	int di, j, cnt, hm = 0, ok = 1, rc = -1;
	if (cfg && !mak4_kind(cfg, "NSString"))
		FAIL("panelAssets must be a path");
	if (cfg) {
		const char *m =
			mak4_asset_path(mak4_utf8(cfg), leg, sizeof(leg));
		snprintf(dir, sizeof(dir), m[0] == '/' ? "%s" : "%s/%s",
		         m[0] == '/' ? m : rt, m);
	} else {
		if (!mak4_asset_dir(rt, "panel", dir, sizeof(dir)))
			snprintf(dir, sizeof(dir), "%s/assets/panel", rt);
		p = pathf("%s/pieces.tsv", dir);
		if (!mak4_stat_is(p, S_IFREG) && slib && realpath(slib, tmp))
			snprintf(dir, sizeof(dir), "%s/assets/panel",
			         dirname(dirname(tmp)));
		free(p);
	}
	CC_SHA256_Init(&fp);
	for (di = 0; di < 3; di++) {
		p = ds[di] ? pathf("%s/%s", dir, ds[di]) : copy_string(dir);
		if (di == 2 && !mak4_dir_exists(p)) {
			free(p);
			continue;
		}
		if ((cnt = scandir(p, &nl, pfilt, alphasort)) < 0) {
			ferr(err, ec, "cannot read panel piece directory: %s",
			     p),
				free(p);
			goto out;
		}
		for (j = 0; j < cnt; j++) {
			c = pathf("%s/%s", p, nl[j]->d_name);
			{
				char *rel = ds[di] ?
				                    pathf("%s/%s", ds[di],
				                          nl[j]->d_name) :
				                    copy_string(nl[j]->d_name);
				int sr = stream_hash(&fp, c, rel, &hm);
				free(c), free(nl[j]);
				if (sr) {
					free(rel);
					while (++j < cnt)
						free(nl[j]);
					free(nl), free(p);
					FAIL("cannot read panel piece");
				}
				mak4_add(ks, STR(rel)), free(rel);
			}
		}
		free(nl), free(p);
	}
	if (!hm)
		FAIL("missing panel assets; run make assets");
	CC_SHA256_Final(dig, &fp), mak4_digest_hex(dig, 32, hex);
	if (!SOK(out, oc, "%s/panel-%s", od, hex))
		FAIL("cached artwork path too long");
	for (i = 0, n = mak4_count(ks); i < n && ok; i++) {
		const char *rel = mak4_utf8(mak4_at(ks, i));
		char *sp = pathf("%s/%s", dir, rel);
		p = pathf("%s/%s", out, rel);
		ok = same_file(sp, p), free(sp), free(p);
	}
	if (!ok) {
		if (!SOK(tmp, sizeof(tmp), "%s.retired.XXXXXX", out) ||
		    !(stg = mkdtemp(tmp)))
			FAIL("cannot create panel artwork cache directory");
		for (i = 0; i < n; i++) {
			const char *rel = mak4_utf8(mak4_at(ks, i));
			char *sp = pathf("%s/%s", dir, rel);
			p = pathf("%s/%s", stg, rel);
			c = copy_string(p), mkdir_p(dirname(c)), free(c);
			if (cpat(sp, p, 0644)) {
				free(sp), free(p),
					ferr(err, ec,
					     "cannot cache panel piece");
				goto out;
			}
			free(sp), free(p);
		}
		if (cache_publish(stg, out) < 0) {
			ferr(err, ec, "publish panel artwork: %s",
			     strerror(errno));
			goto out;
		}
		stg = NULL;
	}
	rc = 0;
out:
	if (stg)
		mak4_remove_tree(stg, 0);
	return rc;
}
#pragma clang diagnostic pop

int
mak4_title_copy_style(const char *rt, const char *slib, const char *od,
                      const char *st, const char *sf, char *err, size_t ec)
{
	const char *sel = getenv("MAK4_MENU_CONFIG"), *rel, *sl;
	char src[PATH_MAX], dst[PATH_MAX], cac[PATH_MAX], ad[PATH_MAX], rn[64];
	void *pool;
	id b, pd, cfg, enc;
	int n, rc = 0;
	size_t rl;
	if (sel && *sel) {
		n = snprintf(src, sizeof(src), sel[0] == '/' ? "%s" : "%s/%s",
		             sel[0] == '/' ? sel : rt, sel);
	} else {
		rel = st[0] == '/' ? st + 1 : st;
		n = snprintf(src, sizeof(src), "%s/%s", rt, rel);
		if (!strncmp(rel, "assets/", 7) &&
		    (sl = strchr(rel + 7, '/')) && sl > rel + 7 &&
		    (rl = (size_t)(sl - (rel + 7))) < sizeof(rn)) {
			memcpy(rn, rel + 7, rl), rn[rl] = '\0';
			if (mak4_asset_dir(rt, rn, ad, sizeof(ad)))
				n = snprintf(src, sizeof(src), "%s%s", ad, sl);
		}
	}
	if (n >= (int)sizeof(src))
		FAIL("config path too long");
	if (!SOK(dst, sizeof(dst), "%s/%s", od, sf))
		FAIL("target style path too long");
	if (strcmp(sf, "bar.json"))
		return cpat(src, dst, 0644) ?
		               ferr(err, ec, "cannot copy style file: %s",
		                    strerror(errno)) :
		               0;
	pool = objc_autoreleasePoolPush(), b = RDAT(src);
	pd = b ? mak4_json_decode(b, 0) : 0;
	if (!mak4_kind(pd, "NSDictionary")) {
		rc = cpat(src, dst, 0644) ?
		             ferr(err, ec, "cannot copy bar configuration") :
		             0;
	} else {
		cfg = mak4_ar(MID(pd, "mutableCopy"));
		if (mak4_get(cfg, "panelAssets") == (id)kCFBooleanFalse)
			mak4_del(cfg, STR("panelAssets"));
		else if (!(rc = cpanel(rt, slib, od,
		                       mak4_get(cfg, "panelAssets"), cac,
		                       sizeof(cac), err, ec)))
			mak4_put(cfg, "panelAssets", STR(cac));
		if (!rc && (!(enc = mak4_json_encode(cfg, 1)) ||
		            mak4_write_atomic(dst, DP(enc), DL(enc), 0644)))
			rc = ferr(err, ec, "cannot write bar configuration");
	}
	return objc_autoreleasePoolPop(pool), rc;
}
