/* Single folder icons: CLI around foldericon-core and the C root broker. */
#define _DARWIN_C_SOURCE
#include <errno.h>
#include <limits.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "asset-path.h"
#include "util.h"
#include "command.h"
#include "icons.h"
#define PM PATH_MAX
#define S(a, b) (!strcmp((a), (b)))
#define P mak4_starts
#define F(b, ...) snprintf((b), sizeof(b), __VA_ARGS__)
#define FH " (see 'mak4 -t --folder -h')\n"
#define AV(...) ((char *[]){ __VA_ARGS__, NULL })
#define FI MAK4_FD_INHERIT
#define RN(...) mak4_run(AV(__VA_ARGS__), FI, FI)
#define EL(...) elevate_run(AV(__VA_ARGS__), 0)
#define W(c, x) ((c) ? (void)(x) : (void)0)
#define I(c, ...)            \
        if (c) {             \
                __VA_ARGS__; \
        }
#define E(...) fprintf(stderr, __VA_ARGS__)
#define ER(...) (E("mak4: " __VA_ARGS__), free(cr), 2)
#define FE mak4_file_exists
#define DE mak4_dir_exists
#define CS copy_string
#define LE mak4_list_entries
#define RP(x)                    \
        ((re = realpath(x, 0)) ? \
                 re :            \
                 (E("mak4: %s: %s\n", x, strerror(errno)), (char *)0))
static const char fusage[] =
	"usage: mak4 -t --folder [set | restore | -s] [<args>]\n\nChanges "
	"folder, drive and place icons in the IconServices cache (default: "
	"-s).\nDefault IMAGE is assets/icons/places/folder; set and restore "
	"elevate.\n\nCommands:\n   set [--fit match|canvas] [--for TARGET] "
	"[IMAGE|DIR] [BACKUP_DIR]\n                              Replace icon "
	"(default fit: match), restart\n                              Dock "
	"and Finder\n   restore BACKUP_DIR         Restore icons, restart "
	"Dock and Finder\n   -s [BACKUP_DIR | TARGET]   Verify backup or "
	"inspect target (default: folder)\n\nTargets: folder (plain folders),"
	" type:UTI (e.g. type:com.apple.home-folder),\n         or a "
	"directory path (e.g. /).\n";
int
folder_icon(const char *rt, int ac, char **av)
{
	const char *c = ac ? av[0] : "-s", *ft = "match", *tg = "folder",
		   *ps[2] = { 0 }, *rs[2], *x, *v, *m, *ka;
	char b[PM], lg[PM], p[PM], f[PM], st[32], *cr,
		*re = 0, *im = 0, *bk = 0, *l, *o, *sv, *tb;
	struct vec a = { 0 }, nm;
	struct passwd *pw;
	time_t nw;
	struct tm tm;
	size_t r, k;
	int i, np = 0, rc = 2, op, dr = 0,
	       kn = S(c, "set") || S(c, "restore") || S(c, "-s");
	for (i = 0; i < ac && !S(av[i], "--"); i++)
		I(S(av[i], "-h") && (!i || kn), return fputs(fusage, stdout),
		  0);
	cr = pathf("%s/build/foldericon-core", rt);
	I(S(c, "-s"),
	  I(ac > 2, return ER("-t --folder -s takes at most BACKUP_DIR or "
	                      "TARGET" FH));
	  rc = ac == 2 && DE(av[1]) && F(p, "%s/manifest.tsv", av[1]) < PM &&
	                       FE(p) ?
	               (RP(av[1]) ? RN(cr, "verify", re) : 1) :
	               RN(cr, "inspect", ac < 2 ? "folder" : av[1]);
	  goto out);
	I(S(c, "restore"),
	  I(ac != 2, return ER("-t --folder restore expects BACKUP_DIR" FH));
	  rc = RP(av[1]) ? EL(cr, "restore", re) : 1;
	  W(re && !rc, (puts("Restored surviving cache entries."), dr = 1));
	  goto out);
	I(!S(c, "set"), return ER("unknown -t --folder command '%s'" FH, c));
	for (i = 1; i < ac; i++) {
		I(S(x = av[i], "--"),
		  while (++i < ac) W(np++ < 2, ps[np - 1] = av[i]);
		  break);
		op = P(x, "--fit") ? 1 : P(x, "--for") ? 2 : 0;
		I(!op || (x[5] && x[5] != '='),
		  I(P(x, "--"), return ER("unknown option '%s'" FH, x));
		  W(np++ < 2, ps[np - 1] = x); continue);
		v = x[5] ? x + 6 : ++i < ac ? av[i] : 0;
		I(!v, return ER("%s needs %s" FH, x,
		                op == 1 ? "match or canvas" : "a target"));
		*(op == 1 ? &ft : &tg) = v;
	}
	m = !S(ft, "match") && !S(ft, "canvas") ?
	            "--fit must be match or canvas" :
	    np > 2 ? "-t --folder set takes at most IMAGE|DIR and BACKUP_DIR" :
	    !np && !S(tg, "folder") ?
	             "IMAGE|DIR is required for --for targets" :
	             0;
	I(m, return ER("%s" FH, m));
	I(!geteuid(),
	  return E("Run set as your normal login user; it elevates only the "
	           "cache write.\n"),
	  free(cr), 1);
	W(!mak4_backups_dir(rt, b, PM), b[0] = 0);
	W(F(lg, "%s/backups", rt) >= PM || S(lg, b), lg[0] = 0);
	rs[0] = b, rs[1] = lg, mak4_vpushm(&a, cr, "status", NULL);
	for (r = 0; r < 2; r++) {
		I(!*rs[r] || LE(rs[r], &nm, 0) < 0, continue);
		for (k = 0; k < nm.n; k++)
			I(*nm.v[k] != '.' &&
			          F(p, "%s/%s", rs[r], nm.v[k]) < PM &&
			          F(f, "%s/fit.txt", p) < PM && FE(f),
			  l = mak4_read_line(f, 3);
			  W(S(l && *l ? l : "folder", tg), vpush(&a, p));
			  free(l));
		vfree(&nm);
	}
	if (a.n > 2) {
		qsort(a.v + 2, a.n - 2, sizeof(*a.v), mak4_name_cmp);
		(void)mak4_capture(vargv(&a), 0, 0, &o), sv = 0;
		for (l = o ? strtok_r(o, "\n", &sv) : 0; l;
		     l = strtok_r(0, "\n", &sv))
			I((tb = strchr(l, '\t')) &&
			          (*tb++ = 0, S(l, "applied")),
			  E("An icon for %s is already applied from %s.\nRun "
			    "mak4 -t --folder restore on it first.\n",
			    tg, tb);
			  return free(o), vfree(&a), free(cr), 1);
		free(o);
	}
	vfree(&a), nw = time(0), localtime_r(&nw, &tm),
		   strftime(st, 32, "%Y%m%d-%H%M%S", &tm);
	W(!mak4_asset_dir(rt, "icons", p, PM), F(p, "%s/assets/icons", rt));
	im = np ? CS(ps[0]) : pathf("%s/places/folder", p);
	W(!*b, F(b, "%s/backups", rt));
	bk = np == 2 ? CS(ps[1]) : pathf("%s/%s-%d", b, st, (int)getpid());
	rc = RN(cr, "prepare", im, bk, (char *)ft, (char *)tg);
	if (!rc && RP(bk))
		W(!(rc = EL(cr, "apply", re)) && !(rc = RN(cr, "verify", re)),
		  (printf("Applied. Keep this backup to undo: %s\n", re),
		   dr = 1));
	else
		W(!rc, rc = 1);
out:
	I(dr,
	  (ka = getenv("MAK4_KILLALL")) && *ka ?
	          (pw = getpwuid(getuid()), F(st, "%d", (int)getuid()),
	           (void)mak4_run(AV((char *)ka, "-u", pw ? pw->pw_name : st,
	                             "Dock", "Finder"),
	                          FI, MAK4_FD_NULL)) :
	          W(restart_dock_finder(),
	            E("WARNING: Dock and Finder restart or module reload "
	              "failed\n")));
	return free(re), free(bk), free(im), free(cr), rc;
}
