/* Pack production binaries, configs, themes, profiles and assets into a
 * deterministic zlib-compressed bundle for embedding into mak4. */
#define _DARWIN_C_SOURCE

#include <CommonCrypto/CommonDigest.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#include <zlib.h>

#include "util.h"

enum {
	PACK_MAGIC_LEN = 4,
	PACK_VERSION = 1,
	PACK_HEADER_LEN = 52,
	PACK_ENTRY_HDR = 14
};

struct pack_entry {
	char *rel;
	unsigned mode;
	uint64_t size;
	unsigned char *data;
};

struct pack_list {
	struct pack_entry *v;
	size_t n, cap;
};

char *argv0 = "mak4-pack";

static void
put_u16(unsigned char *p, uint16_t v)
{
	p[0] = (unsigned char)(v >> 8);
	p[1] = (unsigned char)v;
}

static void
put_u32(unsigned char *p, uint32_t v)
{
	p[0] = (unsigned char)(v >> 24);
	p[1] = (unsigned char)(v >> 16);
	p[2] = (unsigned char)(v >> 8);
	p[3] = (unsigned char)v;
}

static void
put_u64(unsigned char *p, uint64_t v)
{
	p[0] = (unsigned char)(v >> 56);
	p[1] = (unsigned char)(v >> 48);
	p[2] = (unsigned char)(v >> 40);
	p[3] = (unsigned char)(v >> 32);
	p[4] = (unsigned char)(v >> 24);
	p[5] = (unsigned char)(v >> 16);
	p[6] = (unsigned char)(v >> 8);
	p[7] = (unsigned char)v;
}

static int
normalize_rel(const char *path, char *out, size_t cap)
{
	const char *s = path, *p, *seg;
	size_t len;

	if (!s || !*s)
		return -1;
	while (s[0] == '.' && s[1] == '/')
		s += 2;
	if (!*s || s[0] == '/')
		return -1;
	len = strlen(s);
	while (len > 0 && s[len - 1] == '/')
		len--;
	if (!len || len >= cap || len > 65535)
		return -1;
	memcpy(out, s, len);
	out[len] = '\0';
	for (p = out; *p;) {
		seg = p;
		while (*p && *p != '/')
			p++;
		if (p == seg)
			return -1;
		if (p - seg == 1 && seg[0] == '.')
			return -1;
		if (p - seg == 2 && seg[0] == '.' && seg[1] == '.')
			return -1;
		if (*p == '/') {
			if (!p[1])
				return -1;
			p++;
		}
	}
	return 0;
}

static int
is_excluded(const char *rel)
{
	const char *slash = strrchr(rel, '/');
	const char *base = slash ? slash + 1 : rel;
	size_t len = strlen(rel);

	if (!strcmp(base, ".DS_Store"))
		return 1;
	if (!strcmp(rel, "assets/sources") ||
	    mak4_starts(rel, "assets/sources/"))
		return 1;
	if (!strcmp(rel, "assets/tasks/frames") ||
	    mak4_starts(rel, "assets/tasks/frames/"))
		return 1;
	if (mak4_starts(rel, "assets/build-") && !strchr(rel + 13, '/') &&
	    len >= 16 && !strcmp(rel + len - 3, ".sh"))
		return 1;
	return 0;
}

static unsigned char *
read_file_exact(const char *path, uint64_t size)
{
	unsigned char *buf, extra;
	size_t off = 0, need;
	ssize_t r;
	int fd;

	if (size > (uint64_t)SIZE_MAX)
		die("file too large: %s", path);
	need = (size_t)size;
	buf = emalloc(need ? need : 1);
	if ((fd = open(path, O_RDONLY | O_CLOEXEC)) < 0)
		die("open %s:", path);
	while (off < need) {
		r = read(fd, buf + off, need - off);
		if (r < 0 && errno == EINTR)
			continue;
		if (r <= 0)
			die("read %s:", path);
		off += (size_t)r;
	}
	while ((r = read(fd, &extra, 1)) < 0 && errno == EINTR)
		;
	if (r != 0)
		die("file size changed while packing: %s", path);
	close(fd);
	return buf;
}

static void
push_entry(struct pack_list *list, const char *rel, unsigned mode,
           uint64_t size, unsigned char *data)
{
	struct pack_entry *e;

	if (list->n == list->cap) {
		list->cap = list->cap ? list->cap * 2 : 64;
		list->v = erealloc(list->v, list->cap * sizeof(*list->v));
	}
	e = &list->v[list->n++];
	e->rel = copy_string(rel);
	e->mode = mode;
	e->size = size;
	e->data = data;
}

static void
collect_path(struct pack_list *list, const char *path)
{
	char rel[PATH_MAX], child[PATH_MAX];
	struct stat st;
	DIR *dir;
	struct dirent *ent;

	if (normalize_rel(path, rel, sizeof(rel)) < 0)
		die("invalid bundle path: %s", path);
	if (is_excluded(rel))
		return;
	if (lstat(rel, &st) < 0)
		die("lstat %s:", rel);
	if (S_ISDIR(st.st_mode)) {
		if (!(dir = opendir(rel)))
			die("opendir %s:", rel);
		while ((ent = readdir(dir))) {
			if (!strcmp(ent->d_name, ".") ||
			    !strcmp(ent->d_name, ".."))
				continue;
			if (snprintf(child, sizeof(child), "%s/%s", rel,
			             ent->d_name) >= (int)sizeof(child))
				die("path too long: %s/%s", rel, ent->d_name);
			collect_path(list, child);
		}
		closedir(dir);
		return;
	}
	if (S_ISREG(st.st_mode)) {
		if (st.st_size < 0)
			die("invalid file size: %s", rel);
		push_entry(list, rel, (unsigned)(st.st_mode & 0777),
		           (uint64_t)st.st_size,
		           read_file_exact(rel, (uint64_t)st.st_size));
	}
}

static int
entry_cmp(const void *a, const void *b)
{
	const struct pack_entry *x = a, *y = b;

	return strcmp(x->rel, y->rel);
}

static size_t
dedup_entries(struct pack_list *list)
{
	size_t i, keep = 0;

	if (!list->n)
		return 0;
	qsort(list->v, list->n, sizeof(*list->v), entry_cmp);
	for (i = 0; i < list->n; i++) {
		if (keep > 0 &&
		    !strcmp(list->v[keep - 1].rel, list->v[i].rel)) {
			free(list->v[i].rel);
			free(list->v[i].data);
			continue;
		}
		list->v[keep++] = list->v[i];
	}
	list->n = keep;
	return keep;
}

static void
sha256_bytes(const unsigned char *buf, uint64_t len,
             unsigned char out[CC_SHA256_DIGEST_LENGTH])
{
	CC_SHA256_CTX ctx;
	uint64_t off = 0;

	CC_SHA256_Init(&ctx);
	while (off < len) {
		uint64_t left = len - off;
		CC_LONG chunk = left > (1U << 30) ? (CC_LONG)(1U << 30) :
		                                    (CC_LONG)left;

		CC_SHA256_Update(&ctx, buf + off, chunk);
		off += (uint64_t)chunk;
	}
	CC_SHA256_Final(out, &ctx);
}

static int
write_all(int fd, const unsigned char *buf, size_t len)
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

static void
write_bundle(const char *out_path, const struct pack_list *list)
{
	unsigned char hdr[PACK_HEADER_LEN], digest[CC_SHA256_DIGEST_LENGTH];
	unsigned char *raw, *comp, *p;
	uint64_t raw_len = 0, add;
	uLong comp_len;
	char tmp[PATH_MAX];
	size_t i, plen;
	int fd, rc;

	if (list->n > UINT32_MAX)
		die("too many bundle entries");
	for (i = 0; i < list->n; i++) {
		plen = strlen(list->v[i].rel);
		add = (uint64_t)PACK_ENTRY_HDR + plen + list->v[i].size;
		if (raw_len > UINT64_MAX - add)
			die("bundle payload overflow");
		raw_len += add;
	}
	if (raw_len == 0 || raw_len > (uint64_t)ULONG_MAX ||
	    raw_len > (uint64_t)SIZE_MAX)
		die("invalid bundle payload size");
	raw = emalloc((size_t)raw_len);
	p = raw;
	for (i = 0; i < list->n; i++) {
		const struct pack_entry *e = &list->v[i];

		plen = strlen(e->rel);
		put_u16(p, (uint16_t)plen);
		put_u32(p + 2, (uint32_t)e->mode);
		put_u64(p + 6, e->size);
		p += PACK_ENTRY_HDR;
		memcpy(p, e->rel, plen);
		p += plen;
		if (e->size > 0) {
			memcpy(p, e->data, (size_t)e->size);
			p += e->size;
		}
	}
	sha256_bytes(raw, raw_len, digest);
	comp_len = compressBound((uLong)raw_len);
	comp = emalloc((size_t)comp_len);
	rc = compress2(comp, &comp_len, raw, (uLong)raw_len,
	               Z_DEFAULT_COMPRESSION);
	free(raw);
	if (rc != Z_OK)
		die("compress2 failed (%d)", rc);
	memcpy(hdr, "MK4B", PACK_MAGIC_LEN);
	put_u32(hdr + 4, PACK_VERSION);
	memcpy(hdr + 8, digest, CC_SHA256_DIGEST_LENGTH);
	put_u64(hdr + 40, raw_len);
	put_u32(hdr + 48, (uint32_t)list->n);
	if (snprintf(tmp, sizeof(tmp), "%s.tmp.%d", out_path, (int)getpid()) >=
	    (int)sizeof(tmp))
		die("output path too long: %s", out_path);
	unlink(tmp);
	if ((fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644)) <
	    0)
		die("open %s:", tmp);
	rc = write_all(fd, hdr, sizeof(hdr)) < 0 ||
	     write_all(fd, comp, (size_t)comp_len) < 0;
	if (rc) {
		int saved = errno;

		close(fd);
		unlink(tmp);
		errno = saved;
		die("write %s:", tmp);
	}
	if (close(fd) < 0) {
		int saved = errno;

		unlink(tmp);
		errno = saved;
		die("write %s:", tmp);
	}
	free(comp);
	if (rename(tmp, out_path) < 0) {
		int saved = errno;

		unlink(tmp);
		errno = saved;
		die("rename %s:", out_path);
	}
}

int
main(int argc, char **argv)
{
	struct pack_list list = { 0 };
	int i;

	if (argc < 3) {
		fputs("usage: mak4-pack OUTPUT PATH...\n", stderr);
		return 2;
	}
	for (i = 2; i < argc; i++)
		collect_path(&list, argv[i]);
	if (!dedup_entries(&list))
		die("no files to pack");
	write_bundle(argv[1], &list);
	for (i = 0; (size_t)i < list.n; i++) {
		free(list.v[i].rel);
		free(list.v[i].data);
	}
	free(list.v);
	return 0;
}
