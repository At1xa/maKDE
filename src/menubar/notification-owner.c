#include <CoreFoundation/CoreFoundation.h>
#include <fcntl.h>
#include <libproc.h>
#include <mach-o/fat.h>
#include <mach-o/loader.h>
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include "notification-owner.h"
#include "notification-padding.h"

#define BE32(v) __builtin_bswap32(v)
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
slice_flags(const unsigned char *b, size_t sz)
{
	static const char sn[] = "_revealedMenuBarHeight";
	const struct mach_header_64 *h = (const void *)b;
	const struct load_command *lc;
	size_t off = sizeof(*h), toff = 0, tsz = 0, k;
	unsigned i, j;
	int sel = 0, cli = 0;
	if (sz < sizeof(*h) || h->magic != MH_MAGIC_64 ||
	    h->cputype != CPU_TYPE_ARM64 || h->filetype != MH_EXECUTE ||
	    h->ncmds > h->sizeofcmds / sizeof(*lc) ||
	    h->sizeofcmds > sz - sizeof(*h))
		return 0;
	for (i = 0; i < h->ncmds; i++, off += lc->cmdsize) {
		if (off > sizeof(*h) + h->sizeofcmds - sizeof(*lc))
			return 0;
		lc = (const void *)(b + off);
		if (lc->cmdsize < sizeof(*lc) ||
		    lc->cmdsize > sizeof(*h) + h->sizeofcmds - off)
			return 0;
		if (lc->cmd == LC_LOAD_DYLIB ||
		    lc->cmd == LC_LOAD_WEAK_DYLIB) {
			const struct dylib_command *dc = (const void *)lc;
			uint32_t no = dc->dylib.name.offset;
			const char *nm = (const char *)lc + no;
			if (lc->cmdsize >= sizeof(*dc) && no >= sizeof(*dc) &&
			    no < lc->cmdsize &&
			    memchr(nm, '\0', lc->cmdsize - no) &&
			    (strstr(nm, "/MenuBarClient.framework/") ||
			     strstr(nm, "/SystemUIPlugin.framework/")))
				cli = 2;
		} else if (lc->cmd == LC_SEGMENT_64) {
			const struct segment_command_64 *sg = (const void *)lc;
			const struct section_64 *sc = (const void *)(sg + 1);
			if (lc->cmdsize < sizeof(*sg) ||
			    sg->nsects >
			            (lc->cmdsize - sizeof(*sg)) / sizeof(*sc))
				return 0;
			for (j = 0; j < sg->nsects; j++, sc++) {
				int tx = !strncmp(sc->sectname, "__text", 16);
				if (strncmp(sc->segname, "__TEXT", 16) ||
				    (!tx && strncmp(sc->sectname,
				                    "__objc_methname", 16)))
					continue;
				if (sc->offset > sz ||
				    sc->size > sz - sc->offset)
					return 0;
				if (tx) {
					toff = sc->offset;
					tsz = sc->size;
				} else {
					for (k = 0; !sel &&
					            k + sizeof(sn) <= sc->size;
					     k++)
						sel = !memcmp(b + sc->offset +
						                      k,
						              sn, sizeof(sn));
				}
			}
		}
	}
	return cli |
	       (sel && tsz && !(toff % 4) &&
	                        mak4_notification_padding(
					(const void *)(b + toff), tsz / 4) ?
	                1 :
	                0);
}

static int
image_flags(const char *path)
{
	struct stat st;
	struct img_rec *im;
	const struct fat_header *fh;
	const struct fat_arch *fa;
	const unsigned char *p;
	void *b;
	size_t fsz;
	int fd, res = 0;
	uint32_t i, n, off, len;
	if (!path || stat(path, &st) || st.st_size <= 0 ||
	    (uintmax_t)st.st_size > SIZE_MAX)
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
	if ((fd = open(path, O_RDONLY | O_CLOEXEC)) < 0)
		goto out;
	if (fstat(fd, &st) || st.st_size <= 0 ||
	    (uintmax_t)st.st_size > SIZE_MAX) {
		close(fd);
		goto out;
	}
	fsz = (size_t)st.st_size;
	b = mmap(NULL, fsz, PROT_READ, MAP_PRIVATE, fd, 0);
	close(fd);
	if (b == MAP_FAILED)
		goto out;
	p = b;
	fh = b;
	if (fsz >= sizeof(*fh)) {
		if (fh->magic != FAT_CIGAM) {
			res = slice_flags(p, fsz);
		} else if ((n = BE32(fh->nfat_arch)) <=
		           (fsz - sizeof(*fh)) / sizeof(*fa)) {
			fa = (const void *)(fh + 1);
			for (i = 0; i < n; i++, fa++) {
				off = BE32(fa->offset);
				len = BE32(fa->size);
				if (BE32(fa->cputype) == CPU_TYPE_ARM64 &&
				    off <= fsz && len <= fsz - off)
					res |= slice_flags(p + off, len);
			}
		}
	}
	munmap(b, fsz);
	if (icnt < 512 && (im = malloc(sizeof(*im)))) {
		*im = (struct img_rec){ imgs,       st.st_dev,       st.st_ino,
		                        st.st_size, st.st_mtimespec, res };
		imgs = im;
		icnt++;
	}
out:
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
	pid_t *pids;
	int b = proc_listpids(PROC_UID_ONLY, getuid(), NULL, 0), cnt, i;
	if (b <= 0 || !(pids = malloc((size_t)b)))
		return;
	cnt = proc_listpids(PROC_UID_ONLY, getuid(), pids, b) /
	      (int)sizeof(*pids);
	for (i = 0; i < cnt; i++) {
		CFNumberRef v;
		if (pids[i] <= 0 || pids[i] == getpid() ||
		    proc_pidinfo(pids[i], PROC_PIDTBSDINFO, 0, &info,
		                 sizeof(info)) != sizeof(info) ||
		    info.pbi_uid != getuid() ||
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
