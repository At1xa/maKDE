#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <errno.h>
#include <fcntl.h>
#include <libproc.h>
#include <limits.h>
#include <mach-o/fat.h>
#include <mach-o/loader.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "notification-owner.h"
#include "notification-padding.h"

#define HDR_CAP 4096
#define IMG_CAP 1024
#define IMG_MAGIC 0x4d4b4449u
#define IMG_VER 1u
struct img_rec {
	uint64_t dev;
	uint64_t ino;
	int64_t sz;
	int64_t mt_sec;
	int64_t mt_nsec;
	int32_t flags;
	uint32_t used;
};
struct img_hdr {
	uint32_t magic;
	uint32_t ver;
	uint32_t count;
	uint32_t pad;
};
static struct img_rec itab[IMG_CAP];
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static unsigned icnt;
static int iloaded, idirty;

static size_t
img_hash(uint64_t dev, uint64_t ino)
{
	uint64_t h = (dev * 11400714819323198485ULL) ^
	             (ino * 14029467366897019727ULL);
	return (size_t)((h ^ (h >> 32)) & (IMG_CAP - 1));
}
static int
cache_dir(char *buf, size_t cap)
{
	const char *tmp = getenv("TMPDIR");
	int n;
	if (!tmp || !*tmp)
		tmp = "/tmp";
	n = snprintf(buf, cap, "%s/makde", tmp);
	return n > 0 && (size_t)n < cap;
}
static int
cache_path(char *buf, size_t cap)
{
	char dir[PATH_MAX];
	int n;
	if (!cache_dir(dir, sizeof(dir)))
		return 0;
	n = snprintf(buf, cap, "%s/image-flags.cache", dir);
	return n > 0 && (size_t)n < cap;
}
static void
cache_load(void)
{
	char p[PATH_MAX];
	struct img_hdr h;
	struct img_rec *buf;
	int fd;
	uint32_t i;
	ssize_t n;
	if (iloaded)
		return;
	iloaded = 1;
	if (!cache_path(p, sizeof(p)) ||
	    (fd = open(p, O_RDONLY | O_CLOEXEC)) < 0)
		return;
	if (read(fd, &h, sizeof(h)) == (ssize_t)sizeof(h) &&
	    h.magic == IMG_MAGIC && h.ver == IMG_VER && h.count > 0 &&
	    h.count <= IMG_CAP &&
	    (buf = malloc((size_t)h.count * sizeof(*buf)))) {
		n = read(fd, buf, (size_t)h.count * sizeof(*buf));
		if (n > 0) {
			uint32_t got = (uint32_t)((size_t)n / sizeof(*buf));
			for (i = 0; i < got; i++) {
				struct img_rec r = buf[i];
				size_t idx, step;
				if (!r.used || icnt >= IMG_CAP - 64)
					continue;
				idx = img_hash(r.dev, r.ino);
				for (step = 0; step < IMG_CAP; step++) {
					size_t s =
						(idx + step) & (IMG_CAP - 1);
					if (!itab[s].used) {
						itab[s] = r;
						icnt++;
						break;
					}
					if (itab[s].dev == r.dev &&
					    itab[s].ino == r.ino) {
						itab[s] = r;
						break;
					}
				}
			}
		}
		free(buf);
	}
	close(fd);
}
static void
cache_save(void)
{
	char dir[PATH_MAX], p[PATH_MAX], tmp[PATH_MAX];
	struct img_hdr h;
	struct img_rec *out;
	uint32_t i, n = 0;
	int fd;
	pthread_mutex_lock(&lock);
	if (!idirty || !icnt) {
		idirty = 0;
		pthread_mutex_unlock(&lock);
		return;
	}
	out = malloc((size_t)icnt * sizeof(*out));
	if (!out) {
		pthread_mutex_unlock(&lock);
		return;
	}
	for (i = 0; i < IMG_CAP && n < icnt; i++)
		if (itab[i].used)
			out[n++] = itab[i];
	idirty = 0;
	pthread_mutex_unlock(&lock);
	if (!n || !cache_dir(dir, sizeof(dir)) ||
	    snprintf(p, sizeof(p), "%s/image-flags.cache", dir) >=
	            (int)sizeof(p) ||
	    snprintf(tmp, sizeof(tmp), "%s.XXXXXX", p) >= (int)sizeof(tmp)) {
		free(out);
		return;
	}
	if (mkdir(dir, 0700) < 0 && errno != EEXIST) {
		free(out);
		return;
	}
	if ((fd = mkstemp(tmp)) < 0) {
		free(out);
		return;
	}
	(void)fcntl(fd, F_SETFD, FD_CLOEXEC);
	h = (struct img_hdr){ IMG_MAGIC, IMG_VER, n, 0 };
	if (write(fd, &h, sizeof(h)) == (ssize_t)sizeof(h) &&
	    write(fd, out, (size_t)n * sizeof(*out)) ==
	            (ssize_t)((size_t)n * sizeof(*out))) {
		free(out);
		close(fd);
		if (rename(tmp, p) < 0)
			unlink(tmp);
		return;
	}
	free(out);
	close(fd);
	unlink(tmp);
}

static int
pread_all(int fd, void *buf, size_t len, off_t off)
{
	size_t got = 0;
	ssize_t n;
	while (got < len) {
		n = pread(fd, (unsigned char *)buf + got, len - got,
		          off + (off_t)got);
		if (n < 0 && errno == EINTR)
			continue;
		if (n <= 0)
			return 0;
		got += (size_t)n;
	}
	return 1;
}
static const unsigned char *
read_buf(int fd, off_t off, size_t len, unsigned char *sbuf, size_t scap,
         unsigned char **dyn)
{
	unsigned char *dst = sbuf;
	if (len > scap && !(dst = *dyn = malloc(len)))
		return NULL;
	return pread_all(fd, dst, len, off) ? dst : NULL;
}
static int
has_bytes(const unsigned char *buf, size_t len, const char *pat, size_t plen)
{
	return len >= plen && memmem(buf, len, pat, plen) != NULL;
}
static int
scan_fd_bytes(int fd, off_t off, size_t len, const char *pat, size_t plen)
{
	unsigned char buf[HDR_CAP];
	size_t keep = plen > 1 ? plen - 1 : 0, pos = 0, carry = 0, chunk;
	while (pos < len) {
		chunk = len - pos;
		if (chunk > sizeof(buf) - carry)
			chunk = sizeof(buf) - carry;
		if (!pread_all(fd, buf + carry, chunk, off + (off_t)pos))
			return 0;
		if (has_bytes(buf, carry + chunk, pat, plen))
			return 1;
		pos += chunk;
		if (pos < len && keep) {
			size_t avail = carry + chunk;
			carry = avail < keep ? avail : keep;
			memmove(buf, buf + avail - carry, carry);
		}
	}
	return 0;
}
static int
slice_flags(int fd, off_t base, size_t sz, const unsigned char *pre,
            size_t pre_len)
{
	static const char sn[] = "_revealedMenuBarHeight";
	unsigned char hbuf[HDR_CAP], *dyn = NULL, *tdyn = NULL;
	const unsigned char *b, *tb;
	const struct mach_header_64 *h;
	const struct load_command *lc;
	size_t hlen, need, off, toff = 0, tsz = 0, moff = 0, msz = 0;
	unsigned i, j;
	int cli = 0, pad = 0, res = 0;
	if (sz < sizeof(*h))
		return 0;
	hlen = pre && pre_len >= sizeof(*h) ?
	               pre_len :
	               (sz < sizeof(hbuf) ? sz : sizeof(hbuf));
	b = pre && pre_len >= sizeof(*h) ?
	            pre :
	            read_buf(fd, base, hlen, hbuf, sizeof(hbuf), &dyn);
	if (!b)
		return 0;
	h = (const void *)b;
	if (h->magic != MH_MAGIC_64 || h->cputype != CPU_TYPE_ARM64 ||
	    h->filetype != MH_EXECUTE ||
	    h->ncmds > h->sizeofcmds / sizeof(*lc) ||
	    h->sizeofcmds > sz - sizeof(*h))
		return 0;
	need = sizeof(*h) + h->sizeofcmds;
	if (need > hlen) {
		if (!(b = read_buf(fd, base, need, hbuf, sizeof(hbuf), &dyn)))
			goto done;
		hlen = need;
		h = (const void *)b;
	}
	for (off = sizeof(*h), i = 0; i < h->ncmds; i++, off += lc->cmdsize) {
		if (off > need - sizeof(*lc))
			goto done;
		lc = (const void *)(b + off);
		if (lc->cmdsize < sizeof(*lc) || lc->cmdsize > need - off)
			goto done;
		if (lc->cmd == LC_LOAD_DYLIB ||
		    lc->cmd == LC_LOAD_WEAK_DYLIB) {
			const struct dylib_command *dc = (const void *)lc;
			uint32_t no = dc->dylib.name.offset;
			const char *nm = (const char *)lc + no;
			if (lc->cmdsize >= sizeof(*dc) && no >= sizeof(*dc) &&
			    no < lc->cmdsize &&
			    memchr(nm, '\0', lc->cmdsize - no) &&
			    strstr(nm, "/MenuBarClient.framework/"))
				cli = 2;
		} else if (lc->cmd == LC_SEGMENT_64) {
			const struct segment_command_64 *sg = (const void *)lc;
			const struct section_64 *sc = (const void *)(sg + 1);
			if (lc->cmdsize < sizeof(*sg) ||
			    sg->nsects >
			            (lc->cmdsize - sizeof(*sg)) / sizeof(*sc))
				goto done;
			for (j = 0; j < sg->nsects; j++, sc++) {
				int tx = !strncmp(sc->sectname, "__text", 16);
				if (strncmp(sc->segname, "__TEXT", 16) ||
				    (!tx && strncmp(sc->sectname,
				                    "__objc_methname", 16)))
					continue;
				if (sc->offset > sz ||
				    sc->size > sz - sc->offset)
					goto done;
				if (tx) {
					toff = sc->offset;
					tsz = sc->size;
				} else {
					moff = sc->offset;
					msz = sc->size;
				}
			}
		}
	}
	if (msz >= sizeof(sn) && tsz && !(toff % 4) &&
	    (moff <= hlen && msz <= hlen - moff ?
	             has_bytes(b + moff, msz, sn, sizeof(sn)) :
	             scan_fd_bytes(fd, base + (off_t)moff, msz, sn,
	                           sizeof(sn)))) {
		tb = toff <= hlen && tsz <= hlen - toff ?
		             b + toff :
		             read_buf(fd, base + (off_t)toff, tsz, NULL, 0,
		                      &tdyn);
		if (tb)
			pad = mkd_notification_padding((const void *)tb,
			                                tsz / 4);
		free(tdyn);
	}
	res = cli | (pad ? 1 : 0);
done:
	return free(dyn), res;
}
static int
stat_ok(const struct stat *st)
{
	return st->st_size > 0 && (uintmax_t)st->st_size <= SIZE_MAX;
}
static int
image_flags(const char *path)
{
	struct stat st;
	unsigned char hdr[HDR_CAP], *fdyn = NULL;
	const unsigned char *fb;
	const struct fat_header *fh;
	const struct fat_arch *fa;
	size_t fsz, hlen, need, idx, step;
	int fd = -1, res = 0;
	uint32_t i, n, off, len;
	if (!path || stat(path, &st) || !stat_ok(&st))
		return 0;
	pthread_mutex_lock(&lock);
	cache_load();
	idx = img_hash((uint64_t)st.st_dev, (uint64_t)st.st_ino);
	for (step = 0; step < IMG_CAP; step++) {
		struct img_rec *im = &itab[(idx + step) & (IMG_CAP - 1)];
		if (!im->used)
			break;
		if (im->dev == (uint64_t)st.st_dev &&
		    im->ino == (uint64_t)st.st_ino &&
		    im->sz == (int64_t)st.st_size &&
		    im->mt_sec == (int64_t)st.st_mtimespec.tv_sec &&
		    im->mt_nsec == (int64_t)st.st_mtimespec.tv_nsec) {
			res = im->flags;
			pthread_mutex_unlock(&lock);
			return res;
		}
	}
	pthread_mutex_unlock(&lock);
	if ((fd = open(path, O_RDONLY | O_CLOEXEC)) < 0 || fstat(fd, &st) ||
	    !stat_ok(&st))
		goto out;
	fsz = (size_t)st.st_size;
	hlen = fsz < sizeof(hdr) ? fsz : sizeof(hdr);
	if (!pread_all(fd, hdr, hlen, 0))
		goto out;
	fh = (const void *)hdr;
	if (hlen >= sizeof(*fh)) {
		if (fh->magic != FAT_CIGAM) {
			res = slice_flags(fd, 0, fsz, hdr, hlen);
		} else if ((n = __builtin_bswap32(fh->nfat_arch)) <=
		           (fsz - sizeof(*fh)) / sizeof(*fa)) {
			need = sizeof(*fh) + (size_t)n * sizeof(*fa);
			fb = need <= hlen ?
			             hdr :
			             read_buf(fd, 0, need, hdr, 0, &fdyn);
			fa = fb ? (const void *)(fb + sizeof(*fh)) : NULL;
			for (i = 0; fa && i < n; i++, fa++) {
				size_t plen = 0;
				off = __builtin_bswap32(fa->offset);
				len = __builtin_bswap32(fa->size);
				if (__builtin_bswap32(fa->cputype) !=
				            CPU_TYPE_ARM64 ||
				    off > fsz || len > fsz - off)
					continue;
				if (off < hlen)
					plen = hlen - off < len ? hlen - off :
					                          len;
				res |= slice_flags(fd, (off_t)off, len,
				                   plen ? hdr + off : NULL,
				                   plen);
			}
			free(fdyn);
		}
	}
	pthread_mutex_lock(&lock);
	idx = img_hash((uint64_t)st.st_dev, (uint64_t)st.st_ino);
	for (step = 0; step < IMG_CAP; step++) {
		struct img_rec *im = &itab[(idx + step) & (IMG_CAP - 1)];
		if (!im->used || (im->dev == (uint64_t)st.st_dev &&
		                  im->ino == (uint64_t)st.st_ino)) {
			if (!im->used && icnt >= IMG_CAP - 64)
				break;
			if (!im->used)
				icnt++;
			*im = (struct img_rec){
				(uint64_t)st.st_dev,
				(uint64_t)st.st_ino,
				(int64_t)st.st_size,
				(int64_t)st.st_mtimespec.tv_sec,
				(int64_t)st.st_mtimespec.tv_nsec,
				res,
				1,
			};
			idirty = 1;
			break;
		}
	}
	pthread_mutex_unlock(&lock);
out:
	if (fd >= 0)
		close(fd);
	return res;
}
int
mkd_notification_owner_image(const char *p)
{
	return (image_flags(p) & 1) != 0;
}
int
mkd_status_client_image(const char *p)
{
	return (image_flags(p) & 2) != 0;
}
static void
collect(CFMutableSetRef owners, int mask)
{
	pid_t *pids, self = getpid();
	uid_t uid = getuid();
	int b = proc_listpids(PROC_UID_ONLY, uid, NULL, 0), cnt, i;
	uint8_t *hits;
	if (b <= 0 || !(pids = malloc((size_t)b)))
		return;
	cnt = proc_listpids(PROC_UID_ONLY, uid, pids, b) / (int)sizeof(*pids);
	if (cnt <= 0) {
		free(pids);
		return;
	}
	hits = calloc((size_t)cnt, 1);
	if (!hits) {
		free(pids);
		return;
	}
	pthread_mutex_lock(&lock);
	cache_load();
	pthread_mutex_unlock(&lock);
	{
		size_t workers = cnt < 4 ? (size_t)cnt : 4;
		__block size_t next = 0;
		dispatch_apply(
			workers,
			dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0),
			^(size_t w) {
			  char p[PROC_PIDPATHINFO_MAXSIZE];
			  size_t k;
			  (void)w;
			  while ((k = __atomic_fetch_add(
					  &next, 1, __ATOMIC_RELAXED)) <
			         (size_t)cnt) {
				  pid_t pid = pids[k];
				  if (pid > 0 && pid != self &&
				      proc_pidpath(pid, p, sizeof(p)) > 0 &&
				      (image_flags(p) & mask))
					  hits[k] = 1;
			  }
			});
	}
	for (i = 0; i < cnt; i++) {
		CFNumberRef v;
		if (hits[i] &&
		    (v = CFNumberCreate(NULL, kCFNumberIntType, &pids[i]))) {
			CFSetAddValue(owners, v);
			CFRelease(v);
		}
	}
	free(hits);
	free(pids);
	cache_save();
}
void
mkd_status_image_owners(CFMutableSetRef o)
{
	collect(o, 3);
}
