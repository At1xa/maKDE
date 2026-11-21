/* Requires CommonCrypto/CommonDigest.h, errno.h, fcntl.h, stdio.h and
 * unistd.h. MD5 preserves the runtime.lua content identity. */
#ifndef MAK4_DIGEST_H
#define MAK4_DIGEST_H

enum { MAK4_SHA256, MAK4_MD5 };

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
/* Caller owns fd and a hex buffer of 65 bytes (SHA-256) or 33 bytes (MD5). */
static inline int
mak4_digest(int fd, int algorithm, char *out)
{
	union {
		CC_MD5_CTX md5;
		CC_SHA256_CTX sha256;
	} context;
	unsigned char bytes[65536], digest[CC_SHA256_DIGEST_LENGTH];
	ssize_t count;
	size_t i, length = algorithm == MAK4_MD5 ? CC_MD5_DIGEST_LENGTH :
	    CC_SHA256_DIGEST_LENGTH;

	if (algorithm == MAK4_MD5)
		CC_MD5_Init(&context.md5);
	else
		CC_SHA256_Init(&context.sha256);
	while ((count = read(fd, bytes, sizeof(bytes))) != 0) {
		if (count < 0) {
			if (errno == EINTR)
				continue;
			return -1;
		}
		if (algorithm == MAK4_MD5)
			CC_MD5_Update(&context.md5, bytes, (CC_LONG)count);
		else
			CC_SHA256_Update(&context.sha256, bytes, (CC_LONG)count);
	}
	if (algorithm == MAK4_MD5)
		CC_MD5_Final(digest, &context.md5);
	else
		CC_SHA256_Final(digest, &context.sha256);
	for (i = 0; i < length; i++)
		snprintf(out + 2 * i, 3, "%02x", digest[i]);
	return 0;
}
#pragma clang diagnostic pop

/* Hex output needs 65 bytes (SHA-256) or 33 bytes (MD5), including NUL.
 * A failed read leaves out unchanged and preserves its errno across close. */
static inline int
mak4_file_digest(const char *path, int algorithm, char *out)
{
	int fd, result, saved;

	if ((fd = open(path, O_RDONLY | O_CLOEXEC)) < 0)
		return -1;
	result = mak4_digest(fd, algorithm, out);
	saved = errno;
	close(fd);
	errno = saved;
	return result;
}

#endif
