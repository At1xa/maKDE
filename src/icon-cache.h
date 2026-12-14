/* Shared IconServices cache access and measured fitting.
 * Requires stddef.h; inline store helpers also require stdlib.h, string.h and
 * sys/xattr.h. */

#define MAK4_ICON_ERRSZ 256
#define MAK4_ICON_STORE_DEFAULT "/Library/Caches/com.apple.iconservices.store"
#define MAK4_ICON_XATTR "org.mak4.icon-theme"

struct mak4_icon_bytes {
	unsigned char *data;
	size_t len;
};

#ifdef XATTR_NOFOLLOW
static inline const char *
mak4_icon_store(void)
{
	const char *s = getenv("MAK4_ICON_STORE");

	return s && *s ? s : MAK4_ICON_STORE_DEFAULT;
}

static inline int
mak4_icon_valid_name(const char *s)
{
	size_t i;

	if (!s || strlen(s) != 43 || strcmp(s + 36, ".isdata"))
		return 0;
	for (i = 0; i < 36; i++) {
		if (i > 7 && i < 24 && i % 5 == 3) {
			if (s[i] != '-')
				return 0;
		} else if (!strchr("0123456789ABCDEF", s[i])) {
			return 0;
		}
	}
	return 1;
}

static inline int
mak4_icon_has_xattr(const char *path, const char *expect)
{
	char xt[64];
	ssize_t n;
	size_t i;

	n = getxattr(path, MAK4_ICON_XATTR, xt, sizeof(xt), 0, XATTR_NOFOLLOW);
	if (n != 64)
		return 0;
	if (expect)
		return memcmp(xt, expect, 64) == 0;
	for (i = 0; i < 64; i++)
		if (!((xt[i] >= '0' && xt[i] <= '9') ||
		      (xt[i] >= 'a' && xt[i] <= 'f') ||
		      (xt[i] >= 'A' && xt[i] <= 'F')))
			return 0;
	return 1;
}
#endif

void mak4_icon_bytes_free(struct mak4_icon_bytes *b);
int mak4_icon_read(const char *p, struct mak4_icon_bytes *o, char *e,
                   size_t c);
int mak4_icon_write(const char *p, const unsigned char *d, size_t n, char *e,
                    size_t c);
int mak4_icon_main(int argc, char **argv, int is_app);
