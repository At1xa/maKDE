/* Install standalone mkd binary and manuals; remove legacy libexec tree. */
#define _DARWIN_C_SOURCE
#include <errno.h>
#include <limits.h>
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
#define D(c, ...) W(c, die(__VA_ARGS__))
#define I(c, ...)            \
        if (c) {             \
                __VA_ARGS__; \
        }
char *argv0 = "install";
static void
sd(const char *sr, const char *ds)
{
	struct vec v;
	char s[PATH_MAX], d[PATH_MAX];
	size_t i;
	I(mkd_list_entries(sr, &v, 0) < 0, return);
	for (mkdir_p(ds), i = 0; i < v.n; i++) {
		I(v.v[i][0] == '.', continue);
		D(F(s, "%s/%s", sr, v.v[i]) || F(d, "%s/%s", ds, v.v[i]),
		  "path too long: %s", v.v[i]);
		D(mkd_stat_is(s, S_IFREG) && mkd_copy_file(s, d, 0644) < 0,
		  "copy %s to %s:", s, d);
	}
	vfree(&v);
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
	size_t i;
	if (ac > 3) {
		fprintf(stderr, "usage: %s [PREFIX [DESTDIR]]\n", argv0);
		return 2;
	}
	if (*pf != '/' || S(pf, "/") || strchr(pf, '\n') ||
	    F(bs, "%s%s", ds, pf) || F(lg, "%s/libexec/makde", bs)) {
		fprintf(stderr, "%s: invalid PREFIX\n", argv0);
		return 2;
	}
	D(!getcwd(wd, PATH_MAX), "getcwd:");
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
	D(S(lg, rt) || (realpath(lg, rs) && S(rs, rt)),
	  "destination is the source tree");
	D(F(sr, "%s/build/mkd", rt) || !mkd_stat_is(sr, S_IFREG),
	  "%s is missing; run make first", sr);
	D(F(bn, "%s/bin", bs) || F(tm, "%s/.mkd.new.%d", bn, (int)getpid()) ||
	          F(dt, "%s/mkd", bn),
	  "target path too long");
	mkdir_p(bn);
	unlink(tm);
	D(mkd_copy_file(sr, tm, 0755) < 0, "copy %s to %s:", sr, tm);
	W(rename(tm, dt) < 0, (i = (size_t)errno, unlink(tm), errno = (int)i,
	                       die("rename %s:", dt)));
	for (i = 0; i < 2; i++)
		W(!F(a, "%s/build/man/man%d", rt, sc[i]) &&
		          !F(b, "%s/share/man/man%d", bs, sc[i]),
		  sd(a, b));
	mkd_remove_tree(lg, 1);
	D(!*ds && (F(a, "%s/build/.install-prefix", rt) || F(b, "%s\n", pf) ||
	           mkd_write_text(a, b) < 0),
	  "%s:", a);
	fprintf(stderr, "Installed mkd in %s%s\n", ds, pf);
	free(rt);
	return 0;
}
int
main(int ac, char **av)
{
	return install_main(ac, av);
}
