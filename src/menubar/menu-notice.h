/* Requires errno.h, limits.h, math.h, stdlib.h and sys/types.h. */
struct MkdMenuNotice {
	double end;
	pid_t pid;
};
#define MKD_MN_WS(c) ((c) == ' ' || ((c) >= '\t' && (c) <= '\r'))
static inline int
mkd_menu_notice(const char *t, struct MkdMenuNotice *out)
{
	char *e, *p;
	long pid;
	double end;
	if (!t || !out || (pid = strtol(t, &e, 10)) <= 0 || pid > INT_MAX ||
	    e == t || !MKD_MN_WS((unsigned char)*e))
		return 0;
	while (MKD_MN_WS((unsigned char)*e))
		e++;
	p = e;
	errno = 0;
	end = strtod(p, &e);
	if (e == p || errno != 0 || !isfinite(end))
		return 0;
	while (MKD_MN_WS((unsigned char)*e))
		e++;
	return *e ? 0 : (*out = (struct MkdMenuNotice){ end, (pid_t)pid }, 1);
}
