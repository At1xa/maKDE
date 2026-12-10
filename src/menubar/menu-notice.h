/* Requires errno.h, limits.h, math.h, stdlib.h and sys/types.h. */
struct Mak4MenuNotice {
	double end;
	pid_t pid;
};
#define MAK4_MN_WS(c) ((c) == ' ' || ((c) >= '\t' && (c) <= '\r'))
static inline int
mak4_menu_notice(const char *t, struct Mak4MenuNotice *out)
{
	char *e, *p;
	long pid;
	double end;
	if (!t || !out || (pid = strtol(t, &e, 10)) <= 0 || pid > INT_MAX ||
	    e == t || !MAK4_MN_WS((unsigned char)*e))
		return 0;
	while (MAK4_MN_WS((unsigned char)*e))
		e++;
	p = e;
	errno = 0;
	end = strtod(p, &e);
	if (e == p || errno != 0 || !isfinite(end))
		return 0;
	while (MAK4_MN_WS((unsigned char)*e))
		e++;
	return *e ? 0 : (*out = (struct Mak4MenuNotice){ end, (pid_t)pid }, 1);
}
