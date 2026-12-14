#include <CoreFoundation/CoreFoundation.h>
#include <errno.h>
#include <fcntl.h>
#include <libproc.h>
#include <mach-o/fat.h>
#include <mach-o/loader.h>
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "notification-owner.h"
#include "notification-padding.h"

#define HDR_CAP 32768
struct img_rec {
	struct img_rec *next;
	dev_t dev;
	ino_t ino;
	off_t sz;
	struct timespec mt;
	int flags;
};
static struct img_rec *imgs;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static unsigned icnt;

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
	size_t i;
	for (i = 0; len >= plen && i + plen <= len; i++)
		if (buf[i] == (unsigned char)pat[0] &&
		    !memcmp(buf + i, pat, plen))
			return 1;
	return 0;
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
			pad = mak4_notification_padding((const void *)tb,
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
	struct img_rec *im;
	unsigned char hdr[HDR_CAP], *fdyn = NULL;
	const unsigned char *fb;
	const struct fat_header *fh;
	const struct fat_arch *fa;
	size_t fsz, hlen, need;
	int fd = -1, res = 0;
	uint32_t i, n, off, len;
	if (!path || stat(path, &st) || !stat_ok(&st))
		return 0;
	pthread_mutex_lock(&lock);
	for (im = imgs; im; im = im->next)
		if (im->dev == st.st_dev && im->ino == st.st_ino &&
		    im->sz == st.st_size &&
		    im->mt.tv_sec == st.st_mtimespec.tv_sec &&
		    im->mt.tv_nsec == st.st_mtimespec.tv_nsec) {
			res = im->flags;
			goto out;
		}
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
	if (icnt < 512 && (im = malloc(sizeof(*im)))) {
		*im = (struct img_rec){ imgs,       st.st_dev,       st.st_ino,
		                        st.st_size, st.st_mtimespec, res };
		imgs = im;
		icnt++;
	}
out:
	if (fd >= 0)
		close(fd);
	pthread_mutex_unlock(&lock);
	return res;
}
int
mak4_notification_owner_image(const char *p)
{
	return (image_flags(p) & 1) != 0;
}
int
mak4_status_client_image(const char *p)
{
	return (image_flags(p) & 2) != 0;
}
static void
collect(CFMutableSetRef owners, int mask)
{
	struct proc_bsdinfo info;
	char p[PROC_PIDPATHINFO_MAXSIZE];
	pid_t *pids, self = getpid();
	uid_t uid = getuid();
	int b = proc_listpids(PROC_UID_ONLY, uid, NULL, 0), cnt, i;
	if (b <= 0 || !(pids = malloc((size_t)b)))
		return;
	cnt = proc_listpids(PROC_UID_ONLY, uid, pids, b) / (int)sizeof(*pids);
	for (i = 0; i < cnt; i++) {
		CFNumberRef v;
		if (pids[i] <= 0 || pids[i] == self ||
		    proc_pidinfo(pids[i], PROC_PIDTBSDINFO, 0, &info,
		                 sizeof(info)) != sizeof(info) ||
		    info.pbi_uid != uid ||
		    proc_pidpath(pids[i], p, sizeof(p)) <= 0 ||
		    !(image_flags(p) & mask))
			continue;
		if ((v = CFNumberCreate(NULL, kCFNumberIntType, &pids[i]))) {
			CFSetAddValue(owners, v);
			CFRelease(v);
		}
	}
	free(pids);
}
void
mak4_notification_owners(CFMutableSetRef o)
{
	collect(o, 1);
}
void
mak4_status_client_owners(CFMutableSetRef o)
{
	collect(o, 2);
}
void
mak4_status_image_owners(CFMutableSetRef o)
{
	collect(o, 3);
}
