/* Requires CommonCrypto/CommonDigest.h, errno.h, fcntl.h, stddef.h and
 * unistd.h. MD5 preserves the runtime.lua content identity. */

enum {
	MAK4_SHA256,
	MAK4_MD5
};

static inline void
mak4_digest_hex(const unsigned char *in, size_t n, char *out)
{
	static const char hex[] = "0123456789abcdef";
	size_t i;

	for (i = 0; i < n; i++) {
		out[2 * i] = hex[in[i] >> 4];
		out[2 * i + 1] = hex[in[i] & 15];
	}
	out[2 * n] = '\0';
}

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
static inline void
mak4_sha256_bytes(const void *data, size_t len, char out[65])
{
	const unsigned char *p = data;
	unsigned char digest[CC_SHA256_DIGEST_LENGTH];
	CC_SHA256_CTX ctx;
	size_t chunk;

	CC_SHA256_Init(&ctx);
	while (len) {
		chunk = len > 0x40000000U ? 0x40000000U : len;
		CC_SHA256_Update(&ctx, p, (CC_LONG)chunk);
		p += chunk;
		len -= chunk;
	}
	CC_SHA256_Final(digest, &ctx);
	mak4_digest_hex(digest, CC_SHA256_DIGEST_LENGTH, out);
}

/* Caller owns fd and a hex buffer of 65 bytes (SHA-256) or 33 bytes (MD5). */
static inline int
mak4_digest(int fd, int algorithm, char *out)
{
	union {
		CC_MD5_CTX md5;
		CC_SHA256_CTX sha256;
	} ctx;
	unsigned char buf[65536], digest[CC_SHA256_DIGEST_LENGTH];
	ssize_t n;
	int md5 = algorithm == MAK4_MD5;

	if (md5)
		CC_MD5_Init(&ctx.md5);
	else
		CC_SHA256_Init(&ctx.sha256);
	while ((n = read(fd, buf, sizeof(buf))) != 0) {
		if (n < 0) {
			if (errno == EINTR)
				continue;
			return -1;
		}
		if (md5)
			CC_MD5_Update(&ctx.md5, buf, (CC_LONG)n);
		else
			CC_SHA256_Update(&ctx.sha256, buf, (CC_LONG)n);
	}
	if (md5)
		CC_MD5_Final(digest, &ctx.md5);
	else
		CC_SHA256_Final(digest, &ctx.sha256);
	mak4_digest_hex(digest,
	                md5 ? CC_MD5_DIGEST_LENGTH : CC_SHA256_DIGEST_LENGTH,
	                out);
	return 0;
}
#pragma clang diagnostic pop

/* Hex output needs 65 bytes (SHA-256) or 33 bytes (MD5), including NUL.
 * A failed read leaves out unchanged and preserves its errno across close. */
static inline int
mak4_file_digest(const char *path, int algorithm, char *out)
{
	int fd, rc, saved;

	if ((fd = open(path, O_RDONLY | O_CLOEXEC)) < 0)
		return -1;
	rc = mak4_digest(fd, algorithm, out);
	saved = errno;
	close(fd);
	errno = saved;
	return rc;
}
