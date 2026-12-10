/* Install standalone mak4 binary and manuals; remove legacy libexec tree. */
#define _DARWIN_C_SOURCE
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "asset-path.h"
#include "util.h"
#define PM PATH_MAX
#define LEN(a) (sizeof(a) / sizeof(*(a)))
#define S(a, b) (!strcmp((a), (b)))
#define F(b, ...) (snprintf((b), sizeof(b), __VA_ARGS__) >= (int)sizeof(b))
#define W(c, x) ((c) ? (void)(x) : (void)0)
#define D(c, ...) W(c, die(__VA_ARGS__))
#define I(c, ...)            \
        if (c) {             \
                __VA_ARGS__; \
        }
#define REG(p) mak4_stat_is((p), S_IFREG)
#define CS copy_string
#define CF mak4_copy_file
#define RP realpath
char *argv0 = "install";
static void
sd(const char *sr, const char *ds, int mv)
{
	struct stat st;
	struct vec v;
	char s[PM], d[PM];
	size_t i;
	I(mak4_list_entries(sr, &v, 0) < 0, D(mv, "opendir %s:", sr); return);
	for (mkdir_p(ds), i = 0; i < v.n; i++) {
		I(!mv && v.v[i][0] == '.', continue);
		D(F(s, "%s/%s", sr, v.v[i]) || F(d, "%s/%s", ds, v.v[i]),
		  "path too long: %s", v.v[i]);
		I(!mv, D(REG(s) && CF(s, d, 0644) < 0, "copy %s to %s:", s, d);
		  continue);
		I(!lstat(d, &st) || !rename(s, d), continue);
		D(errno != EXDEV || mak4_copy_tree(s, d, 0) < 0,
		  "move %s to %s:", s, d);
	}
	vfree(&v);
}
static int
install_main(int ac, char **av)
{
	static const int sc[2] = { 1, 7 };
	const char *ds = ac > 2 ? av[2] : "",
		   *pf = ac > 1 ? av[1] : "/usr/local", *e;
	char wd[PM], bs[PM], lg[PM], rs[PM], bn[PM], sr[PM], tm[PM], dt[PM],
		a[PM], b[PM], *rt = 0, *sl;
	struct stat st;
	size_t i;
	D(*pf != '/' || S(pf, "/") || strchr(pf, '\n') ||
	          F(bs, "%s%s", ds, pf) || F(lg, "%s/libexec/mak4", bs),
	  "invalid PREFIX");
	D(!getcwd(wd, PM), "getcwd:");
	if (strchr(av[0], '/')) {
		snprintf(a, PM, "%s%s%s", *av[0] == '/' ? "" : wd,
		         *av[0] == '/' ? "" : "/", av[0]);
		for (i = 0; i < 2; i++)
			W((sl = strrchr(a, '/')), sl[sl == a ? 1 : 0] = 0);
		W(RP(a, rs) && !F(b, "%s/Makefile", rs) && REG(b),
		  rt = CS(rs));
	}
	W(!rt && (e = getenv("MAK4_ROOT")) && *e && RP(e, rs), rt = CS(rs));
	W(!rt, rt = CS(REG("build/mak4") && RP(wd, rs) ? rs : wd));
	D(S(lg, rt) || (RP(lg, rs) && S(rs, rt)),
	  "destination is the source tree");
	D(F(sr, "%s/build/mak4", rt) || !REG(sr),
	  "%s is missing; run make first", sr);
	D(F(bn, "%s/bin", bs) || F(tm, "%s/.mak4.new.%d", bn, (int)getpid()) ||
	          F(dt, "%s/mak4", bn),
	  "target path too long");
	mkdir_p(bn), unlink(tm),
		D(CF(sr, tm, 0755) < 0, "copy %s to %s:", sr, tm);
	W(rename(tm, dt) < 0, (i = (size_t)errno, unlink(tm), errno = (int)i,
	                       die("rename %s:", dt)));
	for (i = 0; i < 2; i++)
		W(!F(a, "%s/man/man%d", rt, sc[i]) &&
		          !F(b, "%s/share/man/man%d", bs, sc[i]),
		  sd(a, b, 0));
	W(!*ds && !F(a, "%s/backups", lg) && !lstat(a, &st) &&
	          S_ISDIR(st.st_mode) && mak4_backups_dir(0, b, PM),
	  sd(a, b, 1));
	mak4_remove_tree(lg, 1);
	D(!*ds && (F(a, "%s/build/.install-prefix", rt) || F(b, "%s\n", pf) ||
	           mak4_write_text(a, b) < 0),
	  "%s:", a);
	return fprintf(stderr, "Installed mak4 in %s%s\n", ds, pf), free(rt),
	       0;
}
int
main(int ac, char **av)
{
	return install_main(ac, av);
}
