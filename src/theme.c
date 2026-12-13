#define _DARWIN_C_SOURCE
#include <CoreServices/CoreServices.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <sys/wait.h>
#include <unistd.h>
#include "asset-path.h"
#include "util.h"
#include "command.h"
#include "theme.h"
#define SN(b, ...) snprintf((b), sizeof(b), __VA_ARGS__)
#define E(...) fprintf(stderr, __VA_ARGS__)
#define CS copy_string
#define FE mak4_file_exists
#define DE mak4_dir_exists
#define EQ(a, b) (!strcmp((a), (b)))
#define I(c, x) ((c) ? (void)(x) : (void)0)
#define DIE(x, ...) I((x), die(__VA_ARGS__))
#define HM(d) (SN(mp, "%s/manifest.tsv", (d)), FE(mp))
#define SP(o, e, ...) spawn_exec((char *[]){ __VA_ARGS__, 0 }, (o), (e))
#define VP mak4_vpushm
#define RL mak4_read_line
#define CF8 kCFStringEncodingUTF8
#define PM PATH_MAX
#define GR(p, n, c)                                                   \
        ((p) = (n) < (c) ? (p) :                                      \
                           erealloc((p), ((c) = (c) ? (c) * 2 : 16) * \
                                                 sizeof(*(p))))
#define SL(s)                          \
        (t0 = t0 ? t0 : mak4_now_ms(), \
         I(mak4_env_on("MAK4_TIMING"), \
           E("icon theme %6.1f ms %s\n", (double)(mak4_now_ms() - t0), s)))
#define CT(c)  \
        if (c) \
        continue
#define RV(c, v) \
        if (c)   \
        return (v)
#define D1 _Pragma("clang diagnostic push")
#define D2 _Pragma("clang diagnostic ignored \"-Wdeprecated-declarations\"")
#define D3 _Pragma("clang diagnostic pop")
#define LBL(x)                                                         \
        ((sf = strstr((x), "/assets/icons/")) ? sf + 14 :              \
         !strncmp((x), rt, strlen(rt)) && (x)[strlen(rt)] == '/' ?     \
                                                (x) + strlen(rt) + 1 : \
                                                (x))
struct ent {
	char *tg, *im, *dr;
	int app, st, rs;
	pid_t pid;
};
struct bak {
	char *dr, *tg;
	int st;
};
struct tile {
	char *nm, *af;
	const char *dr, *ow;
	size_t ord;
};
static const char *rt, *vb;
static char *tb, *st, *co, *ac, mp[PM];
static struct ent *es;
static struct bak *bs;
static size_t ne, ec, nb, bc;
static uint64_t t0;
static int
bst(const char *d)
{
	size_t i;
	for (i = 0; i < nb; i++)
		RV(EQ(bs[i].dr, d), bs[i].st);
	return 0;
}
static void
load_tbl(const char *pa, int argc, char **argv)
{
	char *tx = read_text(pa), *ln, *nl, *tg, *im, *e, *s, *p;
	char rel[PM], buf[PM], ht[300], hi[64], m[128], u[256];
	CFStringRef cm, cu;
	struct ent *en;
	size_t n, ml;
	int i, ok, lp;
	DIE(!tx, "open %s:", pa);
	for (ln = tx; *ln; ln = nl) {
		nl = ln + strcspn(ln, "\n"), I(*nl, *nl++ = 0);
		CT(!*ln || *ln == '#');
		tg = strchr(ln, '\t'), im = tg ? strchr(tg + 1, '\t') : 0;
		DIE(!im, "malformed theme entry in %s", pa);
		*tg++ = *im++ = 0, I((e = strpbrk(im, "\t\r")), *e = 0);
		DIE((!EQ(ln, "app") && !EQ(ln, "place")) || !*tg || !*im,
		    "bad entry in %s", pa);
		if (*ln == 'p' && EQ(tg, "host")) {
			ml = sizeof(m), ok = 0;
			if (!sysctlbyname("hw.model", m, &ml, 0, 0) && *m &&
			    (m[127] = 0,
			     (cm = CFStringCreateWithCString(0, m, CF8)))) {
				D1 D2 cu =
					UTTypeCreatePreferredIdentifierForTag(
						CFSTR("com.apple.device-model-"
						      "code"),
						cm, 0);
				if (cu &&
				    CFStringGetCString(cu, u, 256, CF8) && *u)
					lp = UTTypeConformsTo(
						     cu, CFSTR("com.apple.mac."
						               "laptop")) ||
					     strstr(m, "Book"),
					SN(ht, "type:%s", u), ok = 1,
					SN(hi, "devices/computer%s",
					   lp ? "-laptop" : "");
				D3 I(cu, CFRelease(cu)), CFRelease(cm);
			}
			CT(!ok);
			tg = ht, im = EQ(im, "auto") ? hi : im;
		}
		for (i = 0; i < argc && (!*argv[i] || !strstr(tg, argv[i]));
		     i++)
			;
		CT(argc && i == argc);
		GR(es, ne, ec), en = &es[ne++];
		*en = (struct ent){ CS(tg), 0, 0, *ln == 'a', 0, 0, 0 };
		SN(rel, "icons/%s", im);
		en->im = mak4_asset_dir(rt, rel, buf, PM) ?
		                 CS(buf) :
		                 pathf("%s/assets/icons/%s", rt, im);
		s = CS(EQ(tg, "/") ? "root" : tg);
		I((p = strstr(s, "/Applications/")),
		  memmove(p, p + 14, strlen(p + 14) + 1));
		I((n = strlen(s)) >= 4 && EQ(s + n - 4, ".app"), s[n - 4] = 0);
		for (p = s; *p; p++)
			*p = isalnum((unsigned char)*p) || strchr("._-", *p) ?
			             *p :
			             '-';
		en->dr = pathf("%s/%s", st, s + strspn(s, "-")), free(s);
	}
	free(tx);
}
static void
col_b(const char *dr, int one)
{
	struct vec ns = { 0 };
	struct bak *b;
	char p[PM], fp[PM], *s;
	const char *d;
	size_t i, j;
	if (!one && mak4_list_entries(dr, &ns, 0) < 0)
		return DIE(errno != ENOENT, "open %s:", dr);
	for (i = 0; i < (one ? 1 : ns.n); i++) {
		d = one ? dr : (SN(p, "%s/%s", dr, ns.v[i]), p);
		CT((!one && ns.v[i][0] == '.') || !HM(d));
		for (j = 0; j < nb && !EQ(bs[j].dr, d); j++)
			;
		CT(j < nb);
		GR(bs, nb, bc), b = &bs[nb++];
		*b = (struct bak){ CS(d), 0, 0 };
		if (SN(fp, "%s/fit.txt", d), FE(fp))
			s = RL(fp, 3),
			b->tg = s && *s ? s : (free(s), CS("folder"));
		else if (SN(fp, "%s/app.txt", d), FE(fp))
			s = RL(fp, 1), b->tg = pathf("app:%s", s ? s : ""),
			free(s);
	}
	vfree(&ns);
}
static void
load_b(int all)
{
	struct vec a = { 0 };
	char d[PM] = "", lg[PM], *o, *ln, *sv = 0, *tp;
	size_t i;
	int s;
	if (all) {
		I(mak4_backups_dir(rt, d, PM), col_b(d, 0));
		I(SN(lg, "%s/backups", rt) < PM && !EQ(lg, d), col_b(lg, 0));
		col_b(st, 0);
	} else
		for (i = 0; i < ne; i++)
			col_b(es[i].dr, 1);
	if (!nb)
		return;
	for (VP(&a, co, "status", (char *)0), i = 0; i < nb; i++)
		bs[i].st = 0, vpush(&a, bs[i].dr);
	DIE(capture3(vargv(&a), 0, 0, &o), "inspect failed"), vfree(&a);
	for (ln = strtok_r(o, "\n", &sv); ln; ln = strtok_r(0, "\n", &sv)) {
		DIE(!(tp = strchr(ln, '\t')), "bad status"), *tp++ = 0;
		s = EQ(ln, "applied") + 2 * EQ(ln, "partial") +
		    3 * EQ(ln, "none");
		for (i = 0; i < nb; i++)
			I(EQ(bs[i].dr, tp), (bs[i].st = s, i = nb));
	}
	free(o);
}
static int
tnewer(const char *p, const struct timespec *ts)
{
	struct stat sb;
	struct vec ns = { 0 };
	const struct timespec *m = &sb.st_mtimespec;
	char ch[PM];
	size_t i;
	int nw = 0;
	DIE(lstat(p, &sb) < 0, "stat %s:", p);
	RV(!S_ISDIR(sb.st_mode),
	   S_ISREG(sb.st_mode) &&
	           (m->tv_sec > ts->tv_sec ||
	            (m->tv_sec == ts->tv_sec && m->tv_nsec > ts->tv_nsec)));
	DIE(mak4_list_entries(p, &ns, 0) < 0, "open %s:", p);
	for (i = 0; !nw && i < ns.n; i++)
		SN(ch, "%s/%s", p, ns.v[i]), nw = tnewer(ch, ts);
	return vfree(&ns), nw;
}
static int
tcmp(const void *a, const void *b)
{
	const struct tile *l = a, *r = b;
	int d = strcmp(l->nm, r->nm);
	return d ? d : (l->ord > r->ord) - (l->ord < r->ord);
}
static int
rcore(const char *v, const char *f, struct vec *r, int md)
{
	struct vec a = { 0 };
	char **av;
	int rc, o1, o2, dn;
	VP(&a, co, v, (char *)0), I(f, vpush(&a, f));
	vpushv(&a, (int)r->n, r->v), av = vargv(&a);
	if (md == 3) {
		o1 = dup(1), o2 = dup(2), dn = open("/dev/null", O_WRONLY);
		I(dn >= 0, (dup2(dn, 1), dup2(dn, 2), close(dn)));
		rc = elevate_run(av, 1);
		dup2(o1, 1), dup2(o2, 2), close(o1), close(o2);
	} else
		rc = !md     ? run_inherit(av) :
		     md == 1 ? run_null(av) :
		               elevate_run(av, 1);
	return vfree(&a), rc;
}
static pid_t
sp_ent(struct ent *e, size_t i, int vfy, void *ctx)
{
	char p[PM], rl[PM], tg[PM], rs[PM], *s, *dr = e->dr, *im = e->im,
						*et = e->tg;
	struct stat fit;
	size_t j, slen = strlen(st), *cnt = ctx;
	int fd, has;
	pid_t pid;
	if (vfy) {
		RV((e->app && !DE(et)) || !HM(dr), 0);
		SN(p, "%s/%zu", (const char *)ctx, i);
		fd = open(p, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
		DIE(fd < 0, "open %s:", p);
		return pid = SP(fd, fd, co, "verify-size", dr), close(fd), pid;
	}
	RV(!DE(im), (E("skip %s: missing %s\n", et, im), cnt[1]++, 0));
	RV(e->app && !DE(et),
	   (printf("skip %s: not installed\n", et), cnt[0]++, 0));
	I(e->app, DIE(!realpath(et, rl), "resolve %s:", et));
	SN(tg, e->app ? "app:%s" : "%s", e->app ? rl : et);
	for (j = 0; j < nb; j++) {
		CT((mak4_starts(bs[j].dr, st) && bs[j].dr[slen] == '/') ||
		   bs[j].st != 1 || !bs[j].tg || !EQ(bs[j].tg, tg));
		return printf("keep %s: already themed by %s\n", et, bs[j].dr),
		       cnt[0]++, 0;
	}
	if ((has = DE(dr))) {
		SN(p, "%s/fit.txt", dr), s = RL(p, 2);
		SN(rs, s && *s == '/' ? "%s" : "%s/%s",
		   s && *s == '/' ? s : rt, s ? s : "");
		free(s);
		I(stat(p, &fit) < 0, memset(&fit, 0, sizeof(fit)));
		if (!EQ(rs, im) || tnewer(im, &fit.st_mtimespec)) {
			RV(bst(dr) != 3,
			   (E("skip %s: changed; restore first\n", et),
			    cnt[1]++, 0));
			remove_tree(dr), has = 0;
		}
	}
	if (has)
		return EQ(vb, "apply") && bst(dr) == 1 ?
		               0 :
		               (e->st = 2, SP(-2, -1, co, "update", dr));
	RV(!EQ(vb, "apply"), 0);
	return e->st = 1,
	       e->app ? SP(-2, -1, ac, "prepare", et, im, dr, "match") :
	                SP(-2, -1, co, "prepare", im, dr, "match", et);
}
static void
rpool(int vfy, void *ctx)
{
	long nc = sysconf(_SC_NPROCESSORS_ONLN);
	size_t i = 0, j, act = 0, lim = nc > 0 ? (size_t)nc : 1;
	pid_t pid;
	int s;
	while (i < ne || act) {
		while (act && (i == ne || act >= lim)) {
			while ((pid = waitpid(-1, &s, 0)) < 0 &&
			       errno == EINTR)
				;
			if (pid <= 0)
				return;
			s = WIFEXITED(s) ? WEXITSTATUS(s) : 128 + WTERMSIG(s);
			for (j = 0; j < ne; j++)
				I(es[j].pid == pid,
				  (es[j].rs = s, es[j].pid = 0, j = ne));
			act--;
		}
		I(i < ne, (es[i].rs = -1, es[i].pid = 0,
		           I((pid = sp_ent(&es[i], i, vfy, ctx)) > 0,
		             (es[i].pid = pid, act++)),
		           i++));
	}
}
static void
res_sh(struct vec *pd)
{
	struct vec drs = { 0 }, ns = { 0 }, ows = { 0 };
	struct tile *tl = 0, *ow = 0;
	char p[PM], *tx, *ln, *nl, *nm, *af;
	size_t i, j, nt = 0, tc = 0;
	for (col_b(st, 0), i = 0; i < nb; i++)
		I((bs[i].st == 1 || bs[i].st == 2) &&
		          !mak4_vec_has(pd, bs[i].dr),
		  vpush(&drs, bs[i].dr));
	for (vpushv(&drs, (int)pd->n, pd->v), i = 0; i < drs.n; i++) {
		SN(p, "%s/manifest.tsv", drs.v[i]);
		DIE(!(tx = read_text(p)), "open %s:", p);
		for (ln = tx; *ln; ln = nl) {
			nl = ln + strcspn(ln, "\n"), I(*nl, *nl++ = 0);
			nm = strtok(ln, " \t\r");
			af = nm && strtok(0, " \t\r") ? strtok(0, " \t\r") : 0;
			DIE(!af, "bad manifest in %s", drs.v[i]);
			GR(tl, nt, tc);
			tl[nt++] = (struct tile){ CS(nm), CS(af), drs.v[i], 0,
			                          i };
		}
		free(tx);
	}
	I(nt, qsort(tl, nt, sizeof(*tl), tcmp));
	for (i = 0; i < nt; i++)
		if (!ow || !EQ(ow->nm, tl[i].nm))
			ow = &tl[i];
		else
			I(!EQ(ow->dr, tl[i].dr) && !EQ(ow->af, tl[i].af),
			  tl[i].ow = ow->dr);
	for (j = 0; j < drs.n; j++) {
		for (i = 0; i < nt; i++)
			I(tl[i].ow && EQ(tl[i].dr, drs.v[j]),
			  (mak4_vec_add_unique(&ns, tl[i].nm),
			   mak4_vec_add_unique(&ows,
			                       strrchr(tl[i].ow, '/') + 1)));
		CT(!ns.n);
		DIE(rcore("forget", drs.v[j], &ns, 0), "forget failed");
		printf("shared: %s gives %zu bitmap(s) to ",
		       strrchr(drs.v[j], '/') + 1, ns.n);
		qsort(ows.v, ows.n, sizeof(*ows.v), mak4_name_cmp);
		for (i = 0; i < ows.n; i++)
			printf("%s ", ows.v[i]);
		putchar('\n'), vfree(&ns), vfree(&ows);
	}
	for (i = 0; i < nt; i++)
		free(tl[i].nm), free(tl[i].af);
	free(tl), vfree(&drs);
}
int
theme_run(const char *root, const char *verb, int argc, char **argv)
{
	static const char *ss[3] = { "-", "applied", "backup" };
	const char *ev, *s, *sf;
	char tn[256] = "", ov[PM] = "", bd[PM], lg[PM], p[PM], *dr, *o, *q;
	char *av[4] = { 0, "check-size", 0, 0 };
	struct vec ds = { 0 }, a = { 0 };
	struct ent *e;
	size_t cnt[2] = { 0, 0 }, i, j, len, gd = 0, b2 = 0, pr = 0, n, nw;
	long nc;
	pid_t *ch;
	int rc = 0, ls, has, x, bad = 0, fl = 0;
	rt = root, vb = verb, es = 0, bs = 0, ne = ec = nb = bc = 0;
	mak4_kde_resolve_setting("MAK4_ICON_THEME", "kdeglobals][Icons",
	                         "Theme", "", tn, 256);
	I(!*tn, mak4_kde_resolve_setting("MAK4_THEME", "plasmarc][Theme",
	                                 "name", "oxygen", tn, 256));
	tb = mak4_resolve_icon_table(rt, tn, 0, 0);
	if ((ev = getenv("STATE")) && *ev)
		st = CS(ev);
	else {
		s = (s = strrchr(tb, '/')) ? s + 1 : tb, sf = strrchr(s, '.');
		len = sf && sf != s && EQ(sf, ".tsv") ? (size_t)(sf - s) :
		                                        strlen(s);
		I(!mak4_backups_dir(rt, bd, PM), SN(bd, "%s/backups", rt));
		st = pathf("%s/%.*s-theme", bd, (int)len, s);
		SN(lg, "%s/backups/%.*s-theme", rt, (int)len, s);
		I(!EQ(vb, "apply") && !DE(st) && !EQ(lg, st) && DE(lg),
		  (free(st), st = CS(lg)));
	}
	co = av[0] = pathf("%s/build/foldericon-core", rt);
	ac = pathf("%s/build/appicon-core", rt), load_tbl(tb, argc, argv);
	if ((ev = getenv("MAK4_CONFIG_DIR")) && *ev)
		SN(ov, "%s/icons.tsv", ev);
	else if ((ev = getenv("HOME")) && *ev)
		SN(ov, "%s/Library/Application Support/mak4/icons.tsv", ev);
	I(*ov && !EQ(ov, tb) && FE(ov), load_tbl(ov, argc, argv));
	if (EQ(vb, "apply") || EQ(vb, "update")) {
		DIE(!geteuid(), "run as login user, not root");
		t0 = 0, SL("start"), mkdir_p(st), load_b(1), SL("states"),
		rpool(0, cnt);
		for (i = 0; i < ne; i++) {
			e = &es[i], n = 0;
			CT(e->rs < 0);
			if (e->st == 2 && e->rs == 3) {
				I(bst(e->dr) != 1, (vpush(&ds, e->dr), pr++));
				continue;
			}
			if (e->rs) {
				E("skip %s: %s failed\n", e->tg,
				  e->st == 2 ? "update" : "prepare");
				cnt[1]++;
				continue;
			}
			SN(p, "%s/manifest.tsv", e->dr);
			DIE(!(o = read_text(p)), "open %s:", p);
			for (q = o; *q; q++)
				n += *q == '\n';
			free(o), vpush(&ds, e->dr), pr++;
			printf("ready %s -> %s (%zu bitmaps)\n", e->tg,
			       LBL(e->im), n);
		}
		SL("prepared"), I(ds.n, res_sh(&ds)), SL("resolved");
		if (!ds.n)
			puts("Nothing to apply.");
		else if (mak4_env_on("DRY_RUN")) {
			for (i = 0; i < ds.n; i++)
				I((av[2] = ds.v[i], run_null(av)),
				  (E("FAIL size audit: %s\n", ds.v[i]),
				   bad++));
			printf("Dry run: %zu/%zu pass.\n", ds.n - (size_t)bad,
			       ds.n);
			rc = bad != 0;
		} else if (elevate_once() || rcore("expand", 0, &ds, 1))
			rc = 1;
		else {
			if ((rc = rcore("apply", 0, &ds, 3))) {
				nc = sysconf(_SC_NPROCESSORS_ONLN);
				nw = nc > 0 && (size_t)nc < ds.n ? (size_t)nc :
				     nc > 0                      ? ds.n :
				                                   1;
				ch = ecalloc(nw, sizeof(*ch));
				for (i = 0; i < nw; i++) {
					for (VP(&a, co, "update-cached",
					        (char *)0),
					     j = i;
					     j < ds.n; j += nw)
						vpush(&a, ds.v[j]);
					ch[i] = spawn_exec(vargv(&a), -2, -1),
					vfree(&a);
				}
				for (i = 0; i < nw; i++)
					fl |= wait_status(ch[i]) != 0;
				free(ch), DIE(fl, "update-cached failed");
				rc = rcore("apply", 0, &ds, 2);
			}
			I(!rc, printf("Applied %zu targets.\n", ds.n));
		}
		SL("written");
		printf("Themed %zu; %zu kept; %zu failed.\n", pr, cnt[0],
		       cnt[1]);
		vfree(&ds), rc = !!(rc || cnt[1]);
	} else if (EQ(vb, "restore")) {
		for (i = 0; i < ne; i++)
			I(HM(es[i].dr), vpush(&ds, es[i].dr));
		if (!ds.n)
			puts("No theme backups to restore.");
		else if (!(rc = rcore("restore", 0, &ds, 2)))
			printf("Restored %zu targets.\n", ds.n);
		vfree(&ds);
	} else if (EQ(vb, "verify")) {
		load_b(0);
		DIE(!(dr = mak4_mktemp(0, "mak4-verify", 1)), "mkdtemp:");
		for (rpool(1, dr), i = 0; i < ne; i++) {
			CT((e = &es[i])->rs < 0);
			if (e->rs)
				SN(p, "%s/%zu", dr, i),
					o = read_text(p),
					printf("FAIL %s\n%s", e->tg,
					       o ? o : ""),
					free(o), b2++;
			else if (bst(e->dr) != 1)
				printf("FAIL %s\nUncovered cache entries.\n",
				       e->tg),
					b2++;
			else
				gd++;
		}
		remove_tree(dr), free(dr), rc = b2 != 0;
		printf("verify: %zu pass; %zu fail.\n", gd, b2);
	} else if (EQ(vb, "status") || EQ(vb, "list")) {
		for (ls = *vb == 'l', load_b(0), i = 0; i < ne; i++) {
			e = &es[i], has = HM(e->dr), x = has ? bst(e->dr) : 0;
			ls ? (void)printf("%-8s %-60s %s\n",
			                  ss[has ? 1 + (x != 1) : 0], e->tg,
			                  LBL(e->im)) :
			     I((!e->app || DE(e->tg)) && has && x != 1,
			       (printf("Cache mismatch: %s\n", e->tg),
			        rc = 1));
		}
		I(!ls, puts(rc ? "Icon cache differs from the theme." :
		                 "Icon cache matches the theme."));
	} else
		die("unknown theme command: %s", vb);
	for (i = 0; i < ne; i++)
		free(es[i].tg), free(es[i].im), free(es[i].dr);
	for (i = 0; i < nb; i++)
		free(bs[i].dr), free(bs[i].tg);
	return free(es), free(bs), free(tb), free(st), free(co), free(ac), rc;
}
