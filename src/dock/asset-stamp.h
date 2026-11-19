/* Shared file metadata + SHA-256 stamping and uncached image decoding.
 * Define MKD_STAMP_IMAGE (after ImageIO/ImageIO.h) for image loading. */
#define MKD_STAMP_IMG_MAX (64U * 1024U * 1024U)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
typedef CC_SHA256_CTX mkd_stamp_ctx;
struct mkd_asset_stamp {
	unsigned char digest[CC_SHA256_DIGEST_LENGTH];
	int valid;
};
static inline int
mkd_stamp_eq(const struct mkd_asset_stamp *a,
              const struct mkd_asset_stamp *b)
{
	return a->valid && b->valid &&
	       !memcmp(a->digest, b->digest, CC_SHA256_DIGEST_LENGTH);
}
static inline void
mkd_stamp_init(mkd_stamp_ctx *c, struct mkd_asset_stamp *o)
{
	memset(o, 0, sizeof(*o)), CC_SHA256_Init(c);
}
static inline void
mkd_stamp_final(mkd_stamp_ctx *c, struct mkd_asset_stamp *o)
{
	CC_SHA256_Final(o->digest, c), o->valid = 1;
}
static inline void
mkd_stamp_hash_bytes(mkd_stamp_ctx *c, const void *p, size_t n)
{
	if (p && n)
		CC_SHA256_Update(c, p, (CC_LONG)n);
}
static inline void
mkd_stamp_hash_stat(mkd_stamp_ctx *c, const struct stat *lsb,
                    const struct stat *sb)
{
	uint64_t m[10];
	memset(m, 0, sizeof(m));
	m[0] = (uint64_t)sb->st_dev, m[1] = (uint64_t)sb->st_ino;
	m[2] = (uint64_t)sb->st_size, m[6] = (uint64_t)sb->st_mtimespec.tv_sec;
	m[7] = (uint64_t)sb->st_mtimespec.tv_nsec;
	if (lsb && S_ISLNK(lsb->st_mode))
		m[3] = 1, m[4] = (uint64_t)lsb->st_dev,
		m[5] = (uint64_t)lsb->st_ino,
		m[8] = (uint64_t)lsb->st_mtimespec.tv_sec,
		m[9] = (uint64_t)lsb->st_mtimespec.tv_nsec;
	CC_SHA256_Update(c, m, (CC_LONG)sizeof(m));
}
static inline int
mkd_stamp_hash_file(mkd_stamp_ctx *c, const char *tag, const char *path,
                     size_t maxb, unsigned char **bo, size_t *lo)
{
	struct stat lsb, sb;
	unsigned char tmp[4096], *buf = 0, *g;
	size_t cap = 0, n = 0, nc;
	ssize_t r;
	int fd;
	bo ? (*bo = 0) : 0, lo ? (*lo = 0) : 0;
	if (!path || !*path || lstat(path, &lsb) < 0 ||
	    (fd = open(path, O_RDONLY | O_CLOEXEC)) < 0)
		return -1;
	if (fstat(fd, &sb) < 0 || !S_ISREG(sb.st_mode) ||
	    (maxb && (sb.st_size <= 0 || (uint64_t)sb.st_size > maxb)) ||
	    (bo && !(buf = malloc(cap = (size_t)sb.st_size + 1))))
		return close(fd), -1;
	if (tag)
		CC_SHA256_Update(c, tag, (CC_LONG)(strlen(tag) + 1));
	while (1) {
		if (bo && n == cap) {
			nc = maxb && cap * 2 > maxb + 1 ? maxb + 1 : cap * 2;
			if (nc <= cap || !(g = realloc(buf, nc)))
				return free(buf), close(fd), -1;
			buf = g, cap = nc;
		}
		if ((r = read(fd, bo ? buf + n : tmp,
		              bo ? cap - n : sizeof(tmp))) < 0) {
			if (errno == EINTR)
				continue;
			return free(buf), close(fd), -1;
		}
		if (!r)
			break;
		CC_SHA256_Update(c, bo ? buf + n : tmp, (CC_LONG)r);
		if ((n += (size_t)r, maxb && n > maxb))
			return free(buf), close(fd), -1;
	}
	if (close(fd), maxb && !n)
		return free(buf), -1;
	sb.st_size = (off_t)n, mkd_stamp_hash_stat(c, &lsb, &sb);
	return bo ? (*bo = buf, (void)0) : (void)0,
	       lo ? (*lo = n, (void)0) : (void)0, 0;
}
static inline int
mkd_stamp_file(const char *path, size_t maxb, unsigned char **bo, size_t *lo,
                struct mkd_asset_stamp *o)
{
	mkd_stamp_ctx c;
	mkd_stamp_init(&c, o);
	return mkd_stamp_hash_file(&c, 0, path, maxb, bo, lo) < 0 ?
	               -1 :
	               (mkd_stamp_final(&c, o), 0);
}
#pragma clang diagnostic pop
#ifdef MKD_STAMP_IMAGE
static inline CGImageRef
mkd_stamp_load_image(const char *path, struct mkd_asset_stamp *st)
{
	const void *k = kCGImageSourceShouldCache, *v = kCFBooleanFalse;
	unsigned char *buf = 0;
	size_t len = 0;
	CFDataRef d;
	CGImageSourceRef s;
	CFDictionaryRef opt;
	CGImageRef img = 0;
	if (mkd_stamp_file(path, MKD_STAMP_IMG_MAX, &buf, &len, st) < 0)
		return 0;
	if ((d = CFDataCreate(0, buf, (CFIndex)len)), free(buf),
	    (s = d ? CGImageSourceCreateWithData(d, 0) : 0)) {
		opt = CFDictionaryCreate(0, &k, &v, 1,
		                         &kCFTypeDictionaryKeyCallBacks,
		                         &kCFTypeDictionaryValueCallBacks);
		img = CGImageSourceCreateImageAtIndex(s, 0, opt);
		if (opt)
			CFRelease(opt);
		CFRelease(s);
	}
	return d ? (CFRelease(d), img) : img;
}
#endif
