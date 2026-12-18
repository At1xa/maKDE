/* Install standalone mkd binary and manuals; remove legacy libexec tree. */
#define _DARWIN_C_SOURCE
#include <errno.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "util.h"
#define LEN(a) (sizeof(a) / sizeof(*(a)))
#define S(a, b) (!strcmp((a), (b)))
#define F(b, ...) (snprintf((b), sizeof(b), __VA_ARGS__) >= (int)sizeof(b))
#define W(c, x) ((c) ? (void)(x) : (void)0)
char *argv0 = "install";
static int __attribute__((format(printf, 1, 2)))
errf(const char *fmt, ...)
{
	va_list ap;
	int saved = errno;

	fprintf(stderr, "%s: ", argv0 ? argv0 : "install");
	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
	if (fmt[0] && fmt[strlen(fmt) - 1] == ':')
		fprintf(stderr, " %s", strerror(saved));
	fputc('\n', stderr);
	return 1;
}
static int
sd(const char *sr, const char *ds)
{
	struct vec v;
	char s[PATH_MAX], d[PATH_MAX];
	size_t i;
	int rc = 0;

	if (mkd_list_entries(sr, &v, 0) < 0)
		return 0;
	if (mkd_mkdir_p(ds) < 0) {
		vfree(&v);
		return errf("%s:", ds);
	}
	for (i = 0; i < v.n; i++) {
		if (v.v[i][0] == '.')
			continue;
		if (F(s, "%s/%s", sr, v.v[i]) || F(d, "%s/%s", ds, v.v[i])) {
			rc = errf("path too long: %s", v.v[i]);
			break;
		}
		if (mkd_stat_is(s, S_IFREG) && mkd_copy_file(s, d, 0644) < 0) {
			rc = errf("copy %s to %s:", s, d);
			break;
		}
	}
	vfree(&v);
	return rc;
}
static int
install_main(int ac, char **av)
{
	static const int sc[2] = { 1, 7 };
	const char *ds = ac > 2 ? av[2] : "",
		   *pf = ac > 1 ? av[1] : "/usr/local", *e;
	char wd[PATH_MAX], bs[PATH_MAX], lg[PATH_MAX], rs[PATH_MAX],
		bn[PATH_MAX], sr[PATH_MAX], tm[PATH_MAX], dt[PATH_MAX],
		a[PATH_MAX], b[PATH_MAX], *rt = 0, *sl;
	struct stat st;
	size_t i;
	int rc = 1;

	if (ac > 3) {
		fprintf(stderr, "usage: %s [PREFIX [DESTDIR]]\n", argv0);
		return 2;
	}
	if (*pf != '/' || S(pf, "/") || strchr(pf, '\n') ||
	    F(bs, "%s%s", ds, pf) || F(lg, "%s/libexec/makde", bs)) {
		fprintf(stderr, "%s: invalid PREFIX\n", argv0);
		return 2;
	}
	if (!getcwd(wd, PATH_MAX))
		return errf("getcwd:");
	if (strchr(av[0], '/')) {
		snprintf(a, PATH_MAX, "%s%s%s", *av[0] == '/' ? "" : wd,
		         *av[0] == '/' ? "" : "/", av[0]);
		for (i = 0; i < 2; i++)
			W((sl = strrchr(a, '/')), sl[sl == a ? 1 : 0] = 0);
		W(realpath(a, rs) && !F(b, "%s/Makefile", rs) &&
		          mkd_stat_is(b, S_IFREG),
		  rt = copy_string(rs));
	}
	W(!rt && (e = getenv("MKD_ROOT")) && *e && realpath(e, rs),
	  rt = copy_string(rs));
	W(!rt, rt = copy_string(mkd_stat_is("build/mkd", S_IFREG) &&
	                                        realpath(wd, rs) ?
	                                rs :
	                                wd));
	if (S(lg, rt) || (realpath(lg, rs) && S(rs, rt))) {
		rc = errf("destination is the source tree");
		goto out;
	}
	if (F(sr, "%s/build/mkd", rt) || !mkd_stat_is(sr, S_IFREG)) {
		rc = errf("%s is missing; run make first", sr);
		goto out;
	}
	if (F(bn, "%s/bin", bs) ||
	    F(tm, "%s/.mkd.new.%d", bn, (int)getpid()) ||
	    F(dt, "%s/mkd", bn)) {
		rc = errf("target path too long");
		goto out;
	}
	if (mkd_mkdir_p(bn) < 0) {
		rc = errf("%s:", bn);
		goto out;
	}
	unlink(tm);
	if (mkd_copy_file(sr, tm, 0755) < 0) {
		unlink(tm);
		rc = errf("copy %s to %s:", sr, tm);
		goto out;
	}
	if (rename(tm, dt) < 0) {
		int saved = errno;
		unlink(tm);
		errno = saved;
		rc = errf("rename %s:", dt);
		goto out;
	}
	for (i = 0; i < 2; i++) {
		if (!F(a, "%s/build/man/man%d", rt, sc[i]) &&
		    !F(b, "%s/share/man/man%d", bs, sc[i]) && sd(a, b))
			goto out;
	}
	mkd_remove_tree(lg, 0);
	if (lstat(lg, &st) == 0) {
		rc = errf("remove %s:", lg);
		goto out;
	}
	if (!*ds && (F(a, "%s/build/.install-prefix", rt) ||
	             F(b, "%s\n", pf) || mkd_write_text(a, b) < 0)) {
		rc = errf("%s:", a);
		goto out;
	}
	fprintf(stderr, "Installed mkd in %s%s\n", ds, pf);
	rc = 0;
out:
	free(rt);
	return rc;
}
int
main(int ac, char **av)
{
	return install_main(ac, av);
}
