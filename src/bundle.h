/* Requires limits.h, stddef.h and stdint.h. */
#define MK4B_VER 2
#define MK4B_HDR 52
#define MK4B_ENT 14
#define MK4B_MAX (512U * 1024U * 1024U)
#define MK4B_G16(p) ((uint16_t)(((uint16_t)(p)[0] << 8) | (p)[1]))
#define MK4B_G32(p) (((uint32_t)MK4B_G16(p) << 16) | MK4B_G16((p) + 2))
#define MK4B_G64(p) (((uint64_t)MK4B_G32(p) << 32) | MK4B_G32((p) + 4))
static inline int
mk4b_relpath_ok(const char *r, size_t n)
{
	size_t i, s = 0, g;
	if (!n || n >= PATH_MAX || n > 65535 || *r == '/' || r[n - 1] == '/')
		return 0;
	for (i = 0; i <= n; i++)
		if (i < n && !r[i])
			return 0;
		else if (i == n || r[i] == '/') {
			if (!(g = i - s) ||
			    (r[s] == '.' &&
			     (g == 1 || (g == 2 && r[s + 1] == '.'))))
				return 0;
			s = i + 1;
		}
	return 1;
}
int mk4b_validate_and_unpack(const unsigned char *, size_t, const char *,
                             char[65]);
void mkd_bundle_prune(const char *, const char *);
int mkd_bundle_extract(char *, size_t);
