#define _DARWIN_C_SOURCE
#include <CoreServices/CoreServices.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <sys/wait.h>
#include <sys/xattr.h>
#include <unistd.h>
#include "asset-path.h"
#include "icon-cache.h"
#include "kde-core.h"
#include "util.h"
#include "config.h"
#include "theme.h"
#define SN(b, ...) snprintf((b), sizeof(b), __VA_ARGS__)
#define E(...) fprintf(stderr, __VA_ARGS__)
#define EQ(a, b) (!strcmp((a), (b)))
#define I(c, x) ((c) ? (void)(x) : (void)0)
#define DIE(x, ...) I((x), die(__VA_ARGS__))
#define SP(o, e, ...) mkd_spawn((char *[]){ __VA_ARGS__, 0 }, (o), (e), NULL)
#define GR(p, n, c)                                                   \
        ((p) = (n) < (c) ? (p) :                                      \
                           erealloc((p), ((c) = (c) ? (c) * 2 : 16) * \
                                                 sizeof(*(p))))
#define SL(s)                          \
        (t0 = t0 ? t0 : mkd_now_ms(), \
         I(mkd_env_on("MKD_TIMING"), \
           E("icon theme %6.1f ms %s\n", (double)(mkd_now_ms() - t0), s)))
#define CT(c)  \
        if (c) \
        continue
#define RV(c, v) \
        if (c)   \
        return (v)
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
#define LBL(x)                                                         \
        ((sf = strstr((x), "/assets/icons/")) ? sf + 14 :              \
         mkd_starts((x), rt) && (x)[strlen(rt)] == '/' ?              \
                                                (x) + strlen(rt) + 1 : \
                                                (x))
struct ent {
	char *tg, *im, *dr;
	int app, st, rs;
	pid_t pid;
};
struct tile {
	char *nm, *af;
	const char *dr, *ow;
	size_t ord;
};
static const char *rt;
static char *tb, *co, *ac;
static struct ent *es;
static size_t ne, ec;
static uint64_t t0;
int
theme_active_in(const char *root)
{
	const char *dir = mkd_icon_store();
	DIR *dp;
	struct dirent *de;
	struct stat st;
	char p[PATH_MAX];
	int dfd, found = 0;
	if (!(dp = opendir(dir))) {
		/* /Library/Caches/com.apple.iconservices.store is 0711 for
		 * non-root users: fall back to foldericon-core any-themed,
		 * which inspects known filenames from ISIconCache via xattr.
		 */
		if (errno == EACCES && root && *root &&
		    (unsigned)SN(p, "%s/build/foldericon-core", root) <
		            PATH_MAX &&
		    !access(p, X_OK)) {
			char *av[3] = { p, "any-themed", 0 };
			return mkd_run(av, MKD_FD_NULL, MKD_FD_NULL) == 0;
		}
		return 0;
	}
	dfd = dirfd(dp);
	while (!found && (de = readdir(dp))) {
		CT(!mkd_icon_valid_name(de->d_name));
		CT(fstatat(dfd, de->d_name, &st, AT_SYMLINK_NOFOLLOW) ||
		   !S_ISREG(st.st_mode));
		CT((unsigned)SN(p, "%s/%s", dir, de->d_name) >= PATH_MAX);
		I(mkd_icon_has_xattr(p, 0), found = 1);
	}
	closedir(dp);
	return found;
}
int
theme_active(void)
{
	return theme_active_in(rt);
}
static const char *
tgt_spec(const struct ent *e, char *buf, size_t cap)
{
	if (!e->app)
		return e->tg;
	DIE((unsigned)snprintf(buf, cap, "app:%s", e->tg) >= cap,
	    "path too long");
	return buf;
}
static void
add_icon_entry(int is_app, const char *tg, const char *im, int argc,
               char **argv)
{
	char rel[PATH_MAX], buf[PATH_MAX], ht[300], hi[64], m[128], u[256];
	char *ip;
	CFStringRef cm, cu;
	struct ent *en;
	size_t j, ml;
	int i, ok, lp;

	if (!is_app && EQ(tg, "host")) {
		ml = sizeof(m);
		ok = 0;
		if (sysctlbyname("hw.model", m, &ml, 0, 0) || !*m)
			return;
		m[127] = 0;
		if (!(cm = CFStringCreateWithCString(0, m,
		                                     kCFStringEncodingUTF8)))
			return;
		cu = UTTypeCreatePreferredIdentifierForTag(
			CFSTR("com.apple.device-model-code"), cm, 0);
		ok = cu &&
		     CFStringGetCString(cu, u, 256, kCFStringEncodingUTF8) &&
		     *u;
		if (ok) {
			lp = UTTypeConformsTo(cu,
			                      CFSTR("com.apple.mac.laptop")) ||
			     strstr(m, "Book");
			SN(ht, "type:%s", u);
			SN(hi, "devices/computer%s", lp ? "-laptop" : "");
		}
		I(cu, CFRelease(cu));
		CFRelease(cm);
		if (!ok)
			return;
		tg = ht;
		im = EQ(im, "auto") ? hi : im;
	}
	for (i = 0; i < argc && (!*argv[i] || !strstr(tg, argv[i])); i++)
		;
	if (argc && i == argc)
		return;
	SN(rel, "icons/%s", im);
	ip = mkd_asset_dir(rt, rel, buf, PATH_MAX) ?
	             copy_string(buf) :
	             pathf("%s/build/assets/icons/%s", rt, im);
	for (j = 0; j < ne && !(es[j].app == is_app && EQ(es[j].tg, tg)); j++)
		;
	if (j < ne) {
		free(es[j].im);
		es[j].im = ip;
		return;
	}
	GR(es, ne, ec);
	en = &es[ne++];
	*en = (struct ent){ copy_string(tg), ip, 0, is_app, 0, 0, 0 };
}
static void
load_tbl(const char *pa, int argc, char **argv)
{
	char *tx = read_text(pa), *ln, *nl, *tg, *im, *e;
	DIE(!tx, "open %s:", pa);
	for (ln = tx; *ln; ln = nl) {
		nl = ln + strcspn(ln, "\n");
		I(*nl, *nl++ = 0);
		CT(!*ln || *ln == '#');
		tg = strchr(ln, '\t'), im = tg ? strchr(tg + 1, '\t') : 0;
		DIE(!im, "malformed theme entry in %s", pa);
		*tg++ = *im++ = 0;
		I((e = strpbrk(im, "\t\r")), *e = 0);
		DIE((!EQ(ln, "app") && !EQ(ln, "place")) || !*tg || !*im,
		    "bad entry in %s", pa);
		add_icon_entry(*ln == 'a', tg, im, argc, argv);
	}
	free(tx);
}
static void
load_config_overlay(const char *cfg_dir, int argc, char **argv)
{
	static const char *const secs[2] = { "places", "apps" };
	CFMutableDictionaryRef cfg = NULL;
	CFTypeRef icons, sec;
	CFStringRef *ks;
	CFTypeRef *vs;
	char kb[PATH_MAX], vb[PATH_MAX];
	CFIndex n, i;
	int s;

	if (mkd_config_load(cfg_dir, &cfg, NULL, 0) <= 0 || !cfg) {
		if (cfg)
			CFRelease(cfg);
		return;
	}
	icons = mkd_json_get(cfg, "icons");
	for (s = 0; s < 2; s++) {
		sec = mkd_json_get(icons, secs[s]);
		if (!sec || CFGetTypeID(sec) != CFDictionaryGetTypeID())
			continue;
		n = CFDictionaryGetCount((CFDictionaryRef)sec);
		if (n <= 0)
			continue;
		ks = emalloc((size_t)n * sizeof(*ks));
		vs = emalloc((size_t)n * sizeof(*vs));
		CFDictionaryGetKeysAndValues((CFDictionaryRef)sec,
		                             (const void **)ks,
		                             (const void **)vs);
		for (i = 0; i < n; i++) {
			if (CFGetTypeID(ks[i]) != CFStringGetTypeID() ||
			    CFGetTypeID(vs[i]) != CFStringGetTypeID())
				continue;
			if (CFStringGetCString(ks[i], kb, sizeof(kb),
			                       kCFStringEncodingUTF8) &&
			    CFStringGetCString((CFStringRef)vs[i], vb,
			                       sizeof(vb),
			                       kCFStringEncodingUTF8) &&
			    *kb && *vb)
				add_icon_entry(s, kb, vb, argc, argv);
		}
		free(ks);
		free(vs);
	}
	CFRelease(cfg);
}
static void
assign_stage_dirs(const char *stage)
{
	char *s, *p, *dr;
	const char *sl;
	size_t i, j, n;
	for (i = 0; i < ne; i++) {
		s = copy_string(EQ(es[i].tg, "/") ? "root" : es[i].tg);
		I((p = strstr(s, "/Applications/")),
		  memmove(p, p + 14, strlen(p + 14) + 1));
		I((n = strlen(s)) >= 4 && EQ(s + n - 4, ".app"), s[n - 4] = 0);
		for (p = s; *p; p++)
			*p = isalnum((unsigned char)*p) || strchr("._-", *p) ?
			             *p :
			             '-';
		sl = s + strspn(s, "-");
		I(!*sl, sl = "target");
		dr = pathf("%s/%s", stage, sl);
		for (j = 0; j < i && !EQ(es[j].dr, dr); j++)
			;
		if (j < i) {
			free(dr);
			dr = pathf("%s/%s-%zu", stage, sl, i);
		}
		es[i].dr = dr;
		free(s);
	}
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
	int rc;
	mkd_vpushm(&a, co, v, (char *)0);
	I(f, vpush(&a, f));
	I(r, vpushv(&a, (int)r->n, r->v));
	av = vargv(&a);
	rc = !md     ? mkd_run(av, MKD_FD_INHERIT, MKD_FD_INHERIT) :
	     md == 1 ? mkd_run(av, MKD_FD_NULL, MKD_FD_NULL) :
	     md == 2 ? elevate_run(av, 1) :
	               elevate_run(av, 0);
	vfree(&a);
	return rc;
}
static void
query_status(void)
{
	struct vec a = { 0 };
	char tg[PATH_MAX], *o = 0, *ln, *sv = 0, *tp;
	size_t i;
	int s;
	mkd_vpushm(&a, co, "status", (char *)0);
	for (i = 0; i < ne; i++) {
		es[i].st = 0;
		CT(es[i].app && !mkd_dir_exists(es[i].tg));
		mkd_vec_add_unique(&a, tgt_spec(&es[i], tg, PATH_MAX));
	}
	if (a.n == 2)
		return vfree(&a);
	DIE(mkd_capture(vargv(&a), 0, 0, &o), "inspect failed");
	vfree(&a);
	for (ln = strtok_r(o, "\n", &sv); ln; ln = strtok_r(0, "\n", &sv)) {
		DIE(!(tp = strchr(ln, '\t')), "bad status");
		*tp++ = 0;
		s = EQ(ln, "applied") ? 1 : EQ(ln, "partial") ? 2 : 0;
		for (i = 0; i < ne; i++)
			I(EQ(tgt_spec(&es[i], tg, PATH_MAX), tp),
			  es[i].st = s);
	}
	free(o);
}
struct shard {
	int is_app;
	size_t *items;
	size_t nitems;
	pid_t pid;
	int fd;
	char *buf;
	size_t len, cap;
};

static void
shard_parse_lines(struct shard *sh)
{
	char *p = sh->buf, *nl;
	size_t consumed;

	while ((nl = memchr(p, '\n', sh->len - (size_t)(p - sh->buf)))) {
		*nl = '\0';
		if (mkd_starts(p, "OK\t") || mkd_starts(p, "FAIL\t")) {
			int ok = p[0] == 'O';
			char *end = NULL;
			unsigned long idx =
				strtoul(p + (ok ? 3 : 5), &end, 10);
			if (end && *end == '\0' && idx < sh->nitems)
				es[sh->items[idx]].rs = ok ? 0 : 1;
		}
		p = nl + 1;
	}
	consumed = (size_t)(p - sh->buf);
	if (consumed > 0) {
		sh->len -= consumed;
		if (sh->len > 0)
			memmove(sh->buf, p, sh->len);
	}
}

static void
shard_spawn(struct shard *sh)
{
	struct ent *e;
	size_t k;
	int pfd[2];
	char **av;

	if (sh->nitems == 1) {
		e = &es[sh->items[0]];
		e->rs = 1;
		sh->fd = -1;
		sh->pid = sh->is_app ? SP(-2, -1, ac, "prepare", e->tg, e->im,
		                          e->dr, "match") :
		                       SP(-2, -1, co, "prepare", e->im, e->dr,
		                          "match", e->tg);
		return;
	}

	if (pipe(pfd) != 0)
		die("pipe:");
	fcntl(pfd[0], F_SETFD, FD_CLOEXEC);
	fcntl(pfd[1], F_SETFD, FD_CLOEXEC);
	av = ecalloc(sh->nitems * 4 + 3, sizeof(*av));
	av[0] = sh->is_app ? ac : co;
	av[1] = "prepare-batch";
	for (k = 0; k < sh->nitems; k++) {
		e = &es[sh->items[k]];
		e->rs = 1;
		av[2 + k * 4] = e->tg;
		av[2 + k * 4 + 1] = e->im;
		av[2 + k * 4 + 2] = e->dr;
		av[2 + k * 4 + 3] = "match";
	}
	sh->pid = mkd_spawn(av, pfd[1], -1, NULL);
	close(pfd[1]);
	free(av);
	if (sh->pid > 0) {
		sh->fd = pfd[0];
	} else {
		close(pfd[0]);
		sh->fd = -1;
	}
}

static void
run_shards(struct shard *shards, size_t nshards)
{
	struct pollfd *pfds;
	size_t i, open_pipes = 0;

	for (i = 0; i < nshards; i++) {
		shard_spawn(&shards[i]);
		if (shards[i].fd >= 0)
			open_pipes++;
	}

	if (open_pipes > 0) {
		pfds = ecalloc(nshards, sizeof(*pfds));
		while (open_pipes > 0) {
			size_t nf = 0;
			size_t map[nshards];
			for (i = 0; i < nshards; i++) {
				if (shards[i].fd < 0)
					continue;
				pfds[nf].fd = shards[i].fd;
				pfds[nf].events = POLLIN;
				pfds[nf].revents = 0;
				map[nf++] = i;
			}
			if (poll(pfds, (nfds_t)nf, -1) < 0) {
				if (errno == EINTR)
					continue;
				break;
			}
			for (i = 0; i < nf; i++) {
				struct shard *sh = &shards[map[i]];
				char tmp[4096];
				ssize_t n;
				if (!pfds[i].revents)
					continue;
				n = read(sh->fd, tmp, sizeof(tmp));
				if (n > 0) {
					if (sh->len + (size_t)n > sh->cap) {
						size_t ncap =
							sh->cap ? sh->cap * 2 :
								  4096;
						while (ncap <
						       sh->len + (size_t)n)
							ncap *= 2;
						sh->buf = erealloc(sh->buf,
						                   ncap);
						sh->cap = ncap;
					}
					memcpy(sh->buf + sh->len, tmp,
					       (size_t)n);
					sh->len += (size_t)n;
					shard_parse_lines(sh);
				} else if (n == 0 ||
				           (n < 0 && errno != EINTR)) {
					close(sh->fd);
					sh->fd = -1;
					open_pipes--;
				}
			}
		}
		free(pfds);
	}

	for (i = 0; i < nshards; i++) {
		int st = 0;
		pid_t pid;
		if (shards[i].pid <= 0)
			continue;
		while ((pid = waitpid(shards[i].pid, &st, 0)) < 0 &&
		       errno == EINTR)
			;
		if (shards[i].nitems == 1) {
			es[shards[i].items[0]].rs = WIFEXITED(st) ?
			                                    WEXITSTATUS(st) :
			                                    128 + WTERMSIG(st);
		}
		shards[i].pid = 0;
	}
}

static void
rpool(size_t *cnt)
{
	long nc = sysconf(_SC_NPROCESSORS_ONLN);
	size_t lim = nc > 0 ? (size_t)nc : 1;
	size_t *f_idx = NULL, *a_idx = NULL, nf = 0, na = 0;
	size_t wf = 0, wa = 0, nshards, i;
	struct shard *shards;

	if (!ne)
		return;
	f_idx = ecalloc(ne, sizeof(*f_idx));
	a_idx = ecalloc(ne, sizeof(*a_idx));
	for (i = 0; i < ne; i++) {
		es[i].rs = -1;
		es[i].pid = 0;
		if (!mkd_dir_exists(es[i].im)) {
			E("skip %s: missing %s\n", es[i].tg, es[i].im);
			cnt[1]++;
			continue;
		}
		if (es[i].app && !mkd_dir_exists(es[i].tg)) {
			printf("skip %s: not installed\n", es[i].tg);
			cnt[0]++;
			continue;
		}
		if (es[i].app)
			a_idx[na++] = i;
		else
			f_idx[nf++] = i;
	}

	if (nf == 0 && na == 0) {
		free(f_idx);
		free(a_idx);
		return;
	}
	if (nf > 0 && na > 0) {
		if (lim == 1) {
			wf = 1;
			wa = 1;
		} else {
			wf = (nf * lim + (nf + na) / 2) / (nf + na);
			if (wf < 1)
				wf = 1;
			if (wf > nf)
				wf = nf;
			if (wf > lim - 1)
				wf = lim - 1;
			wa = lim - wf;
			if (wa > na)
				wa = na;
		}
	} else if (nf > 0) {
		wf = nf < lim ? nf : lim;
	} else {
		wa = na < lim ? na : lim;
	}

	nshards = wf + wa;
	shards = ecalloc(nshards, sizeof(*shards));
	for (i = 0; i < wf; i++) {
		shards[i].is_app = 0;
		shards[i].fd = -1;
		shards[i].items = ecalloc((nf + wf - 1) / wf, sizeof(size_t));
	}
	for (i = 0; i < nf; i++) {
		struct shard *sh = &shards[i % wf];
		sh->items[sh->nitems++] = f_idx[i];
	}
	for (i = 0; i < wa; i++) {
		shards[wf + i].is_app = 1;
		shards[wf + i].fd = -1;
		shards[wf + i].items =
			ecalloc((na + wa - 1) / wa, sizeof(size_t));
	}
	for (i = 0; i < na; i++) {
		struct shard *sh = &shards[wf + (i % wa)];
		sh->items[sh->nitems++] = a_idx[i];
	}

	if (lim == 1 && nshards == 2) {
		run_shards(&shards[0], 1);
		run_shards(&shards[1], 1);
	} else {
		run_shards(shards, nshards);
	}

	for (i = 0; i < nshards; i++) {
		free(shards[i].items);
		free(shards[i].buf);
	}
	free(shards);
	free(f_idx);
	free(a_idx);
}
static int
res_sh(struct vec *pd)
{
	struct vec ns = { 0 }, ows = { 0 };
	struct tile *tl = 0, *ow = 0;
	char p[PATH_MAX], *tx, *ln, *nl, *nm, *af;
	size_t i, j, nt = 0, tc = 0;
	int rc = 0;
	for (i = 0; i < pd->n && !rc; i++) {
		SN(p, "%s/manifest.tsv", pd->v[i]);
		if (!(tx = read_text(p))) {
			E("open %s: %s\n", p, strerror(errno));
			rc = -1;
			break;
		}
		for (ln = tx; *ln; ln = nl) {
			nl = ln + strcspn(ln, "\n"), I(*nl, *nl++ = 0),
			nm = strtok(ln, " \t\r"),
			af = nm && strtok(0, " \t\r") ? strtok(0, " \t\r") : 0;
			if (!af) {
				E("bad manifest in %s\n", pd->v[i]);
				rc = -1;
				break;
			}
			GR(tl, nt, tc),
				tl[nt++] = (struct tile){ copy_string(nm),
				                          copy_string(af),
				                          pd->v[i], 0, i };
		}
		free(tx);
	}
	if (!rc) {
		for (I(nt, qsort(tl, nt, sizeof(*tl), tcmp)), i = 0; i < nt;
		     i++)
			!ow || !EQ(ow->nm, tl[i].nm) ?
				(void)(ow = &tl[i]) :
				I(!EQ(ow->dr, tl[i].dr) &&
				          !EQ(ow->af, tl[i].af),
				  tl[i].ow = ow->dr);
		for (j = 0; j < pd->n && !rc; j++) {
			for (i = 0; i < nt; i++)
				I(tl[i].ow && EQ(tl[i].dr, pd->v[j]),
				  (mkd_vec_add_unique(&ns, tl[i].nm),
				   mkd_vec_add_unique(
					   &ows, strrchr(tl[i].ow, '/') + 1)));
			CT(!ns.n);
			if (rcore("forget", pd->v[j], &ns, 0)) {
				E("forget failed\n");
				rc = -1;
			} else {
				printf("shared: %s gives %zu bitmap(s) to ",
				       strrchr(pd->v[j], '/') + 1, ns.n);
				for (qsort(ows.v, ows.n, sizeof(*ows.v),
				           mkd_name_cmp),
				     i = 0;
				     i < ows.n; i++)
					printf("%s ", ows.v[i]);
				putchar('\n');
			}
			vfree(&ns);
			vfree(&ows);
		}
	}
	for (i = 0; i < nt; i++) {
		free(tl[i].nm);
		free(tl[i].af);
	}
	free(tl);
	return rc;
}
static int
lnf_ini_lookup(const char *lnf, const char *section, const char *key,
               char *out, size_t size)
{
	char dir[1024], path[1024];
	const char *root;
	size_t idx;
	int rc;
	char *raw;

	if (!lnf || !*lnf || !section || !key)
		return 0;
	for (idx = 0; (rc = mkd_kde_search_dir(idx, dir, sizeof(dir))) >= 0;
	     idx++) {
		if (!rc ||
		    snprintf(path, sizeof(path),
		             "%s/plasma/look-and-feel/%s/contents/defaults",
		             dir, lnf) >= (int)sizeof(path) ||
		    !(raw = read_text(path)))
			continue;
		rc = kde_ini_get_buf(raw, section, key, out, size);
		free(raw);
		if (rc)
			return 1;
	}
	if ((root = getenv("MKD_ROOT")) && *root &&
	    snprintf(path, sizeof(path),
	             "%s/vendor/oxygen/lookandfeel/%s/contents/defaults", root,
	             lnf) < (int)sizeof(path) &&
	    (raw = read_text(path))) {
		rc = kde_ini_get_buf(raw, section, key, out, size);
		free(raw);
		if (rc)
			return 1;
	}
	return 0;
}

int
mkd_kde_resolve_setting(const char *env_name, const char *lnf_section,
                        const char *lnf_key, const char *default_value,
                        char *out, size_t size)
{
	static const struct {
		const char *sec, *key, *jkey;
	} map[3] = {
		{ "plasmarc][Theme", "name", "plasmaTheme" },
		{ "kdeglobals][Icons", "Theme", "iconTheme" },
		{ "kdeglobals][General", "ColorScheme", "colorScheme" },
	};
	const char *v;
	char cfg_dir[1024], theme_name[256], theme_file[1024], lnf[256];
	CFMutableDictionaryRef cdoc = NULL, tdoc = NULL;
	size_t i;
	int n;

	if (!out || !size)
		return 0;
	if (env_name && (v = getenv(env_name)) && *v) {
		n = snprintf(out, size, "%s", v);
		return n > 0 && (size_t)n < size;
	}
	if ((v = getenv("MKD_LOOK_AND_FEEL")) && *v &&
	    lnf_ini_lookup(v, lnf_section, lnf_key, out, size))
		return 1;
	if (mkd_config_dir(cfg_dir, sizeof(cfg_dir))) {
		snprintf(theme_name, sizeof(theme_name), "oxygen");
		if (mkd_config_load(cfg_dir, &cdoc, NULL, 0) > 0 && cdoc)
			mkd_json_str(cdoc, "theme", theme_name,
			             sizeof(theme_name));
		if (cdoc)
			CFRelease(cdoc);
		if (mkd_theme_file(cfg_dir, theme_name, theme_file,
		                   sizeof(theme_file)) &&
		    mkd_json_load_dict(theme_file, &tdoc, NULL, 0) > 0 &&
		    tdoc) {
			for (i = 0; lnf_section && lnf_key && i < 3; i++)
				if (!strcmp(lnf_section, map[i].sec) &&
				    !strcmp(lnf_key, map[i].key) &&
				    mkd_json_str(tdoc, map[i].jkey, out,
				                 size)) {
					CFRelease(tdoc);
					return 1;
				}
			if (mkd_json_str(tdoc, "lookAndFeel", lnf,
			                 sizeof(lnf)) &&
			    lnf_ini_lookup(lnf, lnf_section, lnf_key, out,
			                   size)) {
				CFRelease(tdoc);
				return 1;
			}
			CFRelease(tdoc);
		} else if (tdoc) {
			CFRelease(tdoc);
		}
	}
	n = snprintf(out, size, "%s", default_value);
	return n > 0 && (size_t)n < size;
}

int
theme_run(const char *root, const char *verb, int argc, char **argv)
{
	static const char *const ss[3] = { "-", "applied", "partial" };
	const char *sf;
	char tn[256] = "", cd[PATH_MAX], p[PATH_MAX], tg[PATH_MAX], *stage = 0,
	     *o, *q;
	char *ln, *sv;
	struct vec ds = { 0 }, a = { 0 };
	struct ent *e;
	size_t cnt[2] = { 0, 0 }, i, gd = 0, b2 = 0, pr = 0, n;
	int rc = 0, ls, bad = 0;
	rt = root;
	es = 0;
	ne = ec = 0;
	mkd_kde_resolve_setting("MKD_ICON_THEME", "kdeglobals][Icons",
	                         "Theme", "", tn, 256);
	I(!*tn, mkd_kde_resolve_setting("MKD_THEME", "plasmarc][Theme",
	                                 "name", "oxygen", tn, 256));
	tb = mkd_resolve_icon_table(rt, tn, 0, 0);
	DIE(!tb, "cannot resolve icon table");
	co = pathf("%s/build/foldericon-core", rt);
	ac = pathf("%s/build/appicon-core", rt);
	load_tbl(tb, argc, argv);
	if (mkd_config_dir(cd, PATH_MAX))
		load_config_overlay(cd, argc, argv);
	if (EQ(verb, "apply")) {
		DIE(!geteuid(), "run as login user, not root");
		t0 = 0;
		SL("start");
		DIE(!(stage = mkd_mktemp(0, "mkd-icon-stage", 1)),
		    "mkdtemp:");
		assign_stage_dirs(stage);
		rpool(cnt);
		for (i = 0; i < ne; i++) {
			e = &es[i];
			n = 0;
			CT(e->rs < 0);
			CT(e->rs && (E("skip %s: prepare failed\n", e->tg),
			             cnt[1]++, 1));
			SN(p, "%s/manifest.tsv", e->dr);
			if (!(o = read_text(p))) {
				E("skip %s: open %s: %s\n", e->tg, p,
				  strerror(errno));
				cnt[1]++;
				continue;
			}
			for (q = o; *q; q++)
				n += *q == '\n';
			free(o);
			vpush(&ds, e->dr);
			pr++;
			printf("ready %s -> %s (%zu bitmaps)\n", e->tg,
			       LBL(e->im), n);
		}
		SL("prepared");
		if (ds.n && res_sh(&ds) < 0)
			rc = 1;
		else {
			SL("resolved");
			if (!ds.n)
				puts("Nothing to apply.");
			else if (mkd_env_on("DRY_RUN")) {
				for (i = 0; i < ds.n; i++)
					I(mkd_run((char *[]){ co, "check-size",
					                      ds.v[i], 0 },
					          MKD_FD_NULL, MKD_FD_NULL),
					  (E("FAIL size audit: %s\n", ds.v[i]),
					   bad++));
				printf("Dry run: %zu/%zu pass.\n",
				       ds.n - (size_t)bad, ds.n);
				rc = bad != 0;
			} else if (!(rc = rcore("apply", 0, &ds, 2)))
				printf("Applied %zu targets.\n", ds.n);
		}
		SL("written");
		printf("Themed %zu; %zu kept; %zu failed.\n", pr, cnt[0],
		       cnt[1]);
		mkd_remove_tree(stage, 0);
		free(stage);
		vfree(&ds);
		rc = !!(rc || cnt[1]);
	} else if (EQ(verb, "restore")) {
		if (!argc)
			rc = rcore("reset-themed", 0, 0, 3);
		else {
			mkd_vpushm(&a, co, "reset-list", (char *)0);
			for (i = 0; i < ne; i++) {
				CT(es[i].app && !mkd_dir_exists(es[i].tg));
				mkd_vec_add_unique(
					&a, tgt_spec(&es[i], tg, PATH_MAX));
			}
			if (a.n == 2)
				puts("No matching targets to restore.");
			else if (mkd_capture(vargv(&a), 0, 0, &o)) {
				E("reset-list failed\n");
				free(o);
				rc = 1;
			} else {
				sv = 0;
				for (ln = strtok_r(o, "\n", &sv); ln;
				     ln = strtok_r(0, "\n", &sv)) {
					mkd_chomp(ln);
					I(*ln, mkd_vec_add_unique(&ds, ln));
				}
				free(o);
				if (!ds.n)
					puts("No cached icons to restore.");
				else
					rc = rcore("reset-delete", 0, &ds, 3);
			}
			vfree(&a);
			vfree(&ds);
		}
	} else if (EQ(verb, "verify")) {
		for (query_status(), i = 0; i < ne; i++) {
			e = &es[i];
			CT(e->app && !mkd_dir_exists(e->tg));
			e->st == 1 ?
				gd++ :
				(printf("FAIL %s\n%s\n", e->tg,
				        e->st == 2 ?
				                "Uncovered cache entries." :
				                "Not themed."),
				 b2++);
		}
		rc = b2 != 0;
		printf("verify: %zu pass; %zu fail.\n", gd, b2);
	} else if (EQ(verb, "status") || EQ(verb, "list")) {
		for (ls = *verb == 'l', query_status(), i = 0; i < ne; i++)
			e = &es[i],
			ls ? (void)printf("%-8s %-60s %s\n", ss[e->st], e->tg,
			                  LBL(e->im)) :
			     I((!e->app || mkd_dir_exists(e->tg)) &&
			               e->st != 1,
			       (printf("Cache mismatch: %s\n", e->tg),
			        rc = 1));
		I(!ls, puts(rc ? "Icon cache differs from the theme." :
		                 "Icon cache matches the theme."));
	} else
		die("unknown theme command: %s", verb);
	for (i = 0; i < ne; i++) {
		free(es[i].tg);
		free(es[i].im);
		free(es[i].dr);
	}
	free(es);
	free(tb);
	free(co);
	free(ac);
	es = 0;
	ne = ec = 0;
	tb = co = ac = 0;
	return rc;
}
