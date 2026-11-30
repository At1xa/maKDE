/* Self-extracting runtime bundle stored in __DATA,__mak4bundle. */
#define _DARWIN_C_SOURCE

#include <CommonCrypto/CommonDigest.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <libproc.h>
#include <limits.h>
#include <mach-o/getsect.h>
#include <mach-o/ldsyms.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>

#include "bundle.h"

enum {
	BUNDLE_HEADER_LEN = 52,
	BUNDLE_ENTRY_HDR = 14,
	BUNDLE_VERSION = 1,
	BUNDLE_MAX_RAW = 512U * 1024U * 1024U
};

struct bundle_hdr {
	uint32_t version, count;
	uint64_t raw_len;
	unsigned char digest[CC_SHA256_DIGEST_LENGTH];
	char hex[CC_SHA256_DIGEST_LENGTH * 2 + 1];
};

static uint16_t
get_u16(const unsigned char *p)
{
	return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static uint32_t
get_u32(const unsigned char *p)
{
	return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
	       ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static uint64_t
get_u64(const unsigned char *p)
{
	return ((uint64_t)p[0] << 56) | ((uint64_t)p[1] << 48) |
	       ((uint64_t)p[2] << 40) | ((uint64_t)p[3] << 32) |
	       ((uint64_t)p[4] << 24) | ((uint64_t)p[5] << 16) |
	       ((uint64_t)p[6] << 8) | (uint64_t)p[7];
}

static int
read_bundle_section(struct bundle_hdr *hdr, const unsigned char **comp,
                    unsigned long *comp_sz)
{
	unsigned long sz = 0;
	const unsigned char *sec;
	size_t i;

	sec = getsectiondata(&_mh_execute_header, "__DATA", "__mak4bundle",
	                     &sz);
	if (!sec || sz == 0)
		return 0;
	if (sz < BUNDLE_HEADER_LEN || memcmp(sec, "MK4B", 4) != 0)
		return -1;
	hdr->version = get_u32(sec + 4);
	memcpy(hdr->digest, sec + 8, CC_SHA256_DIGEST_LENGTH);
	hdr->raw_len = get_u64(sec + 40);
	hdr->count = get_u32(sec + 48);
	if (hdr->version != BUNDLE_VERSION || hdr->raw_len == 0 ||
	    hdr->raw_len > BUNDLE_MAX_RAW || hdr->count == 0)
		return -1;
	for (i = 0; i < CC_SHA256_DIGEST_LENGTH; i++)
		snprintf(hdr->hex + 2 * i, 3, "%02x", hdr->digest[i]);
	*comp = sec + BUNDLE_HEADER_LEN;
	*comp_sz = sz - BUNDLE_HEADER_LEN;
	return 1;
}

static int
is_dir_local(const char *path)
{
	struct stat st;

	return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static int
mkdir_p_local(const char *path)
{
	char copy[PATH_MAX], *p;

	if (!path || !*path)
		return -1;
	if (is_dir_local(path))
		return 0;
	if (snprintf(copy, sizeof(copy), "%s", path) >= (int)sizeof(copy))
		return -1;
	for (p = copy + 1; *p; p++) {
		if (*p != '/')
			continue;
		*p = '\0';
		if (*copy && mkdir(copy, 0755) < 0 && errno != EEXIST)
			return -1;
		*p = '/';
	}
	if (mkdir(copy, 0755) < 0 && errno != EEXIST)
		return -1;
	return is_dir_local(copy) ? 0 : -1;
}

static int
mkdir_parents_local(const char *path)
{
	char dir[PATH_MAX], *slash;

	if (snprintf(dir, sizeof(dir), "%s", path) >= (int)sizeof(dir))
		return -1;
	if (!(slash = strrchr(dir, '/')) || slash == dir)
		return 0;
	*slash = '\0';
	return mkdir_p_local(dir);
}

static void
remove_tree_local(const char *path)
{
	struct stat st;
	DIR *dir;
	struct dirent *ent;
	char child[PATH_MAX];

	if (lstat(path, &st) < 0)
		return;
	if (!S_ISDIR(st.st_mode)) {
		unlink(path);
		return;
	}
	if ((dir = opendir(path))) {
		while ((ent = readdir(dir))) {
			if (!strcmp(ent->d_name, ".") ||
			    !strcmp(ent->d_name, ".."))
				continue;
			if (snprintf(child, sizeof(child), "%s/%s", path,
			             ent->d_name) < (int)sizeof(child))
				remove_tree_local(child);
		}
		closedir(dir);
	}
	rmdir(path);
}

static int
write_all_fd(int fd, const unsigned char *buf, size_t len)
{
	size_t off = 0;
	ssize_t w;

	while (off < len) {
		w = write(fd, buf + off, len - off);
		if (w < 0 && errno == EINTR)
			continue;
		if (w <= 0)
			return -1;
		off += (size_t)w;
	}
	return 0;
}

static int
write_mode_file(const char *path, const unsigned char *data, size_t len,
                unsigned mode)
{
	int fd, bad;

	if (mkdir_parents_local(path) < 0)
		return -1;
	if ((fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC,
	               mode & 0777)) < 0)
		return -1;
	bad = write_all_fd(fd, data, len) < 0 || fchmod(fd, mode & 0777) < 0;
	if (close(fd) < 0 || bad)
		return -1;
	return 0;
}

static int
ready_matches(const char *target, const char *ready, const char *hex)
{
	char buf[66];
	ssize_t n;
	int fd;

	if (!is_dir_local(target))
		return 0;
	if ((fd = open(ready, O_RDONLY | O_CLOEXEC)) < 0)
		return 0;
	n = read(fd, buf, sizeof(buf));
	close(fd);
	if (n < 64)
		return 0;
	if (memcmp(buf, hex, 64) != 0)
		return 0;
	return n == 64 || (n == 65 && buf[64] == '\n');
}

static int
valid_relpath(const char *rel, size_t len)
{
	size_t i, start = 0;

	if (!len || len >= PATH_MAX || rel[0] == '/' || rel[len - 1] == '/')
		return 0;
	for (i = 0; i <= len; i++) {
		if (i < len && rel[i] == '\0')
			return 0;
		if (i == len || rel[i] == '/') {
			size_t seg = i - start;

			if (seg == 0)
				return 0;
			if (seg == 1 && rel[start] == '.')
				return 0;
			if (seg == 2 && rel[start] == '.' &&
			    rel[start + 1] == '.')
				return 0;
			start = i + 1;
		}
	}
	return 1;
}

static int
verify_payload(const struct bundle_hdr *hdr, const unsigned char *raw)
{
	unsigned char got[CC_SHA256_DIGEST_LENGTH];
	CC_SHA256_CTX ctx;
	uint64_t off = 0, dsize;
	uint32_t i;
	uint16_t plen;

	CC_SHA256_Init(&ctx);
	while (off < hdr->raw_len) {
		uint64_t left = hdr->raw_len - off;
		CC_LONG chunk = left > (1U << 30) ? (CC_LONG)(1U << 30) :
		                                    (CC_LONG)left;

		CC_SHA256_Update(&ctx, raw + off, chunk);
		off += (uint64_t)chunk;
	}
	CC_SHA256_Final(got, &ctx);
	if (memcmp(got, hdr->digest, CC_SHA256_DIGEST_LENGTH) != 0)
		return -1;
	off = 0;
	for (i = 0; i < hdr->count; i++) {
		if (off + BUNDLE_ENTRY_HDR > hdr->raw_len)
			return -1;
		plen = get_u16(raw + off);
		dsize = get_u64(raw + off + 6);
		off += BUNDLE_ENTRY_HDR;
		if (plen == 0 || (uint64_t)plen > hdr->raw_len - off)
			return -1;
		if (!valid_relpath((const char *)(raw + off), plen))
			return -1;
		off += plen;
		if (dsize > hdr->raw_len - off)
			return -1;
		off += dsize;
	}
	return off == hdr->raw_len ? 0 : -1;
}

static int
write_entries(const struct bundle_hdr *hdr, const unsigned char *raw,
              const char *stage)
{
	char path[PATH_MAX];
	uint64_t off = 0, dsize;
	uint32_t i, mode;
	uint16_t plen;

	for (i = 0; i < hdr->count; i++) {
		plen = get_u16(raw + off);
		mode = get_u32(raw + off + 2);
		dsize = get_u64(raw + off + 6);
		off += BUNDLE_ENTRY_HDR;
		if (snprintf(path, sizeof(path), "%s/%.*s", stage, (int)plen,
		             (const char *)(raw + off)) >= (int)sizeof(path))
			return -1;
		off += plen;
		if (write_mode_file(path, raw + off, (size_t)dsize, mode) < 0)
			return -1;
		off += dsize;
	}
	return 0;
}

static int
path_under(const char *proc_path, const char *dir)
{
	size_t len = strlen(dir);

	if (!len || strncmp(proc_path, dir, len) != 0)
		return 0;
	return proc_path[len] == '\0' || proc_path[len] == '/';
}

static int
dir_in_use(const char *cand, const pid_t *pids, int count)
{
	char real[PATH_MAX], pbuf[PROC_PIDPATHINFO_MAXSIZE];
	int i, has_real;

	has_real = realpath(cand, real) != NULL;
	for (i = 0; i < count; i++) {
		if (pids[i] <= 0)
			continue;
		if (proc_pidpath(pids[i], pbuf, sizeof(pbuf)) <= 0)
			continue;
		if (path_under(pbuf, cand) ||
		    (has_real && path_under(pbuf, real)))
			return 1;
	}
	return 0;
}

static void
prune_stale_runtimes(const char *cache, const char *keep)
{
	int est, bytes, n;
	pid_t *pids;
	DIR *dir;
	struct dirent *ent;
	char cand[PATH_MAX];

	if ((est = proc_listallpids(NULL, 0)) <= 0)
		return;
	bytes = (est + 64) * (int)sizeof(*pids);
	if (!(pids = malloc((size_t)bytes)))
		return;
	if ((n = proc_listallpids(pids, bytes)) <= 0) {
		free(pids);
		return;
	}
	if (n > bytes / (int)sizeof(*pids))
		n = bytes / (int)sizeof(*pids);
	if ((dir = opendir(cache))) {
		while ((ent = readdir(dir))) {
			if (strncmp(ent->d_name, "runtime-", 8) != 0 ||
			    !strcmp(ent->d_name, keep))
				continue;
			if (snprintf(cand, sizeof(cand), "%s/%s", cache,
			             ent->d_name) >= (int)sizeof(cand))
				continue;
			if (!dir_in_use(cand, pids, n))
				remove_tree_local(cand);
		}
		closedir(dir);
	}
	free(pids);
}

static int
resolve_targets(const char *hex, char *cache, size_t cache_sz, char *target,
                size_t target_sz, char *runtime_name, size_t rname_sz,
                int *prune)
{
	const char *env = getenv("MAK4_RUNTIME_DIR");
	const char *home = getenv("HOME");
	const char *tmp = getenv("TMPDIR");
	char *slash;
	size_t len;

	if (env && *env) {
		if (snprintf(target, target_sz, "%s", env) >= (int)target_sz)
			return -1;
		len = strlen(target);
		while (len > 1 && target[len - 1] == '/')
			target[--len] = '\0';
		if (!strcmp(target, "/"))
			return -1;
		if (snprintf(cache, cache_sz, "%s", target) >= (int)cache_sz)
			return -1;
		if ((slash = strrchr(cache, '/')))
			slash[slash == cache ? 1 : 0] = '\0';
		else
			snprintf(cache, cache_sz, ".");
		runtime_name[0] = '\0';
		*prune = 0;
		return 0;
	}
	if (home && *home) {
		if (snprintf(cache, cache_sz, "%s/Library/Caches/mak4",
		             home) >= (int)cache_sz)
			return -1;
	} else if (tmp && *tmp) {
		len = strlen(tmp);
		while (len > 1 && tmp[len - 1] == '/')
			len--;
		if (snprintf(cache, cache_sz, "%.*s/mak4-cache", (int)len,
		             tmp) >= (int)cache_sz)
			return -1;
	} else {
		if (snprintf(cache, cache_sz, "/tmp/mak4-cache") >=
		    (int)cache_sz)
			return -1;
	}
	if (snprintf(runtime_name, rname_sz, "runtime-%.16s", hex) >=
	    (int)rname_sz)
		return -1;
	if (snprintf(target, target_sz, "%s/%s", cache, runtime_name) >=
	    (int)target_sz)
		return -1;
	*prune = 1;
	return 0;
}

static int
copy_out(const char *src, char *out, size_t size)
{
	int n = snprintf(out, size, "%s", src);

	return (n > 0 && (size_t)n < size) ? 1 : -1;
}

int
mak4_bundle_id(char *out, size_t size)
{
	struct bundle_hdr hdr;
	const unsigned char *comp = NULL;
	unsigned long comp_sz = 0;
	int rc;

	if (!out || size < CC_SHA256_DIGEST_LENGTH * 2 + 1)
		return -1;
	rc = read_bundle_section(&hdr, &comp, &comp_sz);
	if (rc <= 0)
		return rc;
	memcpy(out, hdr.hex, CC_SHA256_DIGEST_LENGTH * 2 + 1);
	return 1;
}

int
mak4_bundle_extract(char *out, size_t size)
{
	struct bundle_hdr hdr;
	const unsigned char *comp = NULL;
	unsigned long comp_sz = 0;
	uLong dst_len;
	unsigned char *raw;
	char cache[PATH_MAX], target[PATH_MAX], ready[PATH_MAX];
	char stage[PATH_MAX], stage_ready[PATH_MAX], runtime_name[64];
	char ready_body[66];
	int rc, prune = 0, err;

	if (!out || !size)
		return -1;
	rc = read_bundle_section(&hdr, &comp, &comp_sz);
	if (rc <= 0)
		return rc;
	if (resolve_targets(hdr.hex, cache, sizeof(cache), target,
	                    sizeof(target), runtime_name, sizeof(runtime_name),
	                    &prune) < 0)
		return -1;
	if (snprintf(ready, sizeof(ready), "%s/.ready", target) >=
	    (int)sizeof(ready))
		return -1;
	if (ready_matches(target, ready, hdr.hex))
		return copy_out(target, out, size);
	if (snprintf(stage, sizeof(stage), "%s/.stage.%.16s.%d", cache,
	             hdr.hex, (int)getpid()) >= (int)sizeof(stage))
		return -1;
	if (snprintf(stage_ready, sizeof(stage_ready), "%s/.ready", stage) >=
	    (int)sizeof(stage_ready))
		return -1;
	if (!(raw = malloc((size_t)hdr.raw_len)))
		return -1;
	dst_len = (uLong)hdr.raw_len;
	if (uncompress(raw, &dst_len, comp, comp_sz) != Z_OK ||
	    (uint64_t)dst_len != hdr.raw_len ||
	    verify_payload(&hdr, raw) < 0) {
		free(raw);
		return -1;
	}
	if (mkdir_p_local(cache) < 0) {
		free(raw);
		return -1;
	}
	remove_tree_local(stage);
	if (mkdir(stage, 0755) < 0) {
		free(raw);
		return -1;
	}
	rc = write_entries(&hdr, raw, stage);
	free(raw);
	if (rc < 0) {
		remove_tree_local(stage);
		return -1;
	}
	snprintf(ready_body, sizeof(ready_body), "%s\n", hdr.hex);
	if (write_mode_file(stage_ready, (const unsigned char *)ready_body, 65,
	                    0644) < 0) {
		remove_tree_local(stage);
		return -1;
	}
	if (rename(stage, target) < 0) {
		err = errno;
		remove_tree_local(stage);
		if ((err == EEXIST || err == ENOTEMPTY || err == ENOTDIR) &&
		    ready_matches(target, ready, hdr.hex))
			return copy_out(target, out, size);
		return -1;
	}
	if (prune)
		prune_stale_runtimes(cache, runtime_name);
	return copy_out(target, out, size);
}
