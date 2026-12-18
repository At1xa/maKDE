#include "helpers.h"
#include <CoreGraphics/CoreGraphics.h>
#include <mach/mach.h>
#include <math.h>
#include <objc/message.h>
#include <pthread.h>
#include <ptrauth.h>
#include <sys/mman.h>
#include "../src/menubar/code-page.h"
#include "../src/menubar/server-popup.h"
#include "../src/menubar/server-sky.h"
#include "../src/menubar/server-style.h"
#include "../src/objc.h"

#define NEAR(a, b) (fabs((a) - (b)) < 1e-4)
#define HID(m, i) (MB((m)->l[i], "isHidden") != 0)
#define OP(l) MSG(float, (l), "opacity")
#define SUB(p, s) fsub((p), "makde.menubar." s, NULL)
#define WR(p, o, v) memcpy((p) + (o), &(v), sizeof(v))
#define PJ(s) mkd_style_parse_json((s), &c, &err)
#define EA mkd_style_effective_alpha(&c)
#define RESP(o, s, e) (!mkd_responds((o), s) || (e))
#define INC(i) __atomic_add_fetch(&T.n[i], 1u, __ATOMIC_RELAXED)
#define FORK(m, k)                    \
        for ((k) = 0; (k) < 2; (k)++) \
                if ((m) & (1u << (k)))
#define FN(E, T, x)                                             \
        ((T)ptrauth_sign_unauthenticated((void *)(E)->sites[x], \
                                         ptrauth_key_function_pointer, 0))
typedef void (*UpdFn)(void *, void *, uint32_t, void *, uint8_t, uint8_t,
                      uint8_t, uint8_t, uint8_t, uint8_t, const CGRect *,
                      const CGRect *);
typedef void (*RshFn)(void *, CGRect, float, uint32_t, uint8_t, double,
                      void *);
typedef void (*PktFn)(void *, uint8_t);
typedef void (*UndFn)(void *, const void *);
typedef int (*DrkFn)(void *, CGRect);
static const size_t OFF[2][7] = {
	{ 0x60, 0x40, 0x48, 0x50, 0x78, 0xa8, 0xf8 },  /* LiveActivitiesQFA */
	{ 0x98, 0x70, 0x78, 0x80, 0xb0, 0xe0, 0x150 }, /* Solarium */
};
static const int H0[2][5] = { { 0, 1, 0, 0, 1 }, { 1, 0, 0, 1, 0 } };
static const int H1[2][5] = { { 1, 0, 1, 1, 0 }, { 0, 1, 1, 0, 1 } };
static const double OP0[2] = { 0.65, 0.45 }, OP1[2] = { 0.35, 0.25 };
struct mock {
	unsigned char sp[0x160], ctx[0x170], ow[0x240];
	void *vt[10], *aux[2];
	id root, l[6];
};
struct wjob {
	const struct mkd_style_test_env *env;
	int kind, op; /* 0=upd, 1=rsh, 2=pkt */
};
static struct mock ms[3]; /* [0]=QFA, [1]=Solarium, [2]=other */
static unsigned wmask;
static struct {
	int inw;
	unsigned n[11]; /* u,r,p,d,k,sh,op,sr,rb,sout,rin */
	uint8_t ufl, ub5, ub6;
	uint32_t rnt;
	uint64_t rfl;
	double rd;
	void *rsp;
	const CGRect *ur1, *ur2;
	CGRect krc;
} T;
static struct {
	pthread_mutex_t lk;
	pthread_cond_t cv;
	int mode, in, go;
} R = { PTHREAD_MUTEX_INITIALIZER, PTHREAD_COND_INITIALIZER, 0, 0, 0 };

static void
race_pt(int want)
{
	int m = __atomic_load_n(&R.mode, __ATOMIC_ACQUIRE);
	if (m == 3 && want == 1)
		return __atomic_store_n(&R.in, 1, __ATOMIC_RELEASE);
	if (m != want)
		return;
	pthread_mutex_lock(&R.lk), R.in++, pthread_cond_broadcast(&R.cv);
	while (!R.go)
		pthread_cond_wait(&R.cv, &R.lk);
	pthread_mutex_unlock(&R.lk);
}
static id
fsub(id p, const char *nm, unsigned *cnt)
{
	id ss = MID(p, "sublayers"), hit = NULL, sub;
	unsigned long i, n = mkd_count(ss);
	const char *s;
	if (cnt)
		*cnt = 0;
	for (i = 0; i < n; i++)
		if ((sub = mkd_at(ss, i)) &&
		    (s = mkd_cstr(MID(sub, "name"))) && !strcmp(s, nm))
			hit = hit ? hit : sub, cnt ? (*cnt)++ : 0;
	return hit;
}
#define DEF_I(K)                                                              \
        static void i_u##K(void *c, void *s, uint32_t f, void *w, uint8_t a,  \
                           uint8_t b, uint8_t d, uint8_t e, uint8_t g,        \
                           uint8_t h, const CGRect *x, const CGRect *y)       \
        {                                                                     \
                id l = NULL;                                                  \
                int i;                                                        \
                (void)s, (void)w, CHECK(f == 0x1234u && a && !b && d && !e);  \
                INC(0), T.ub5 = g, T.ub6 = h, T.ur1 = x, T.ur2 = y;           \
                for (i = 3; i < 5; i++)                                       \
                        if (memcpy(&l, (const char *)c + OFF[K][i],           \
                                   sizeof(id)),                               \
                            l)                                                \
                                MV1(l, "setHidden:", BOOL, NO);               \
                race_pt(1);                                                   \
        }                                                                     \
        static void i_r##K(void *c, CGRect r, float f, uint32_t n, uint8_t b, \
                           double d, void *s)                                 \
        {                                                                     \
                id rt = NULL;                                                 \
                (void)f, (void)b, INC(1), T.rnt = n, T.rd = d, T.rsp = s;     \
                if (memcpy(&rt, (const char *)c + OFF[K][0], sizeof(id)), rt) \
                        MV1(rt, "setBounds:", CGRect,                         \
                            CGRectMake(0, 0, r.size.width, r.size.height));   \
                race_pt(1);                                                   \
        }
DEF_I(0)
DEF_I(1)
static void
i_p(void *c, uint8_t s)
{
	(void)c, (void)s, INC(2);
}
static void
i_d(void *s, const void *p)
{
	(void)s, INC(3), T.ufl = ((const uint8_t *)p)[0x18];
}
static int
i_k(void *d, CGRect r)
{
	return (void)d, INC(4), T.krc = r, 7;
}
static void
f_sh(void *w)
{
	(void)w, INC(5), race_pt(2);
}
static void
f_op(void *s)
{
	(void)s, INC(6);
}
static void
f_sr(void *s, uint64_t f)
{
	(void)s, (T.inw ? 0 : INC(9)), INC(7), T.rfl = f;
}
static void
f_rb(void)
{
	(T.inw ? INC(10) : 0), INC(8);
}
static void
f_walk(void (^v)(void *))
{
	unsigned char e[sizeof(ms[0].sp)];
	int i;
	T.inw = 1, v(NULL);
	for (i = 0; i < 3; i++)
		if (i == 2 || (wmask & (1u << i)))
			memcpy(e, ms[i].sp, sizeof(e)), v(e),
				memset(e, 0xaa, sizeof(e));
	T.inw = 0;
}
static uint32_t *
stub(const void *fn, uint32_t orig[4])
{
	uint32_t w[9] = { 0xd503237f, 0xd503201f, 0xd503201f,
	                  0xd503201f, 0xd50323ff, 0x58000050,
	                  0xd61f0200, 0,          0 };
	uintptr_t a = (uintptr_t)ptrauth_strip((void *)fn,
	                                       ptrauth_key_function_pointer);
	uint32_t *pg = mmap(NULL, vm_page_size, PROT_READ | PROT_WRITE,
	                    MAP_PRIVATE | MAP_ANON, -1, 0);
	CHECK(pg != MAP_FAILED);
	memcpy(&w[7], &a, sizeof(a)), memcpy(pg, w, sizeof(w)),
		memcpy(orig, w, 16);
	return CHECK(!mprotect(pg, vm_page_size, PROT_READ | PROT_EXEC)), pg;
}
static void
set_layers(struct mock *m, const int hid[5], double op2)
{
	int i;
	for (i = 0; i < 5; i++)
		MV1(m->l[i], "setHidden:", BOOL, hid[i] != 0);
	MV1(m->l[2], "setOpacity:", float, (float)op2);
}
static void
mk_ctx(struct mock *m, uint32_t *usite, int k, const int hid[5], double op2)
{
	const size_t *o = OFF[k];
	float sc = 2.0f;
	void *p, *vt;
	int i;
	memset(m, 0, sizeof(*m));
	if (usite)
		m->vt[7] = ptrauth_sign_unauthenticated(
			(void *)usite, ptrauth_key_function_pointer,
			ptrauth_blend_discriminator(&m->vt[7], 0xd596));
	vt = ptrauth_sign_unauthenticated(
		(void *)m->vt, ptrauth_key_process_independent_data,
		ptrauth_blend_discriminator((void *)m->ctx, 0x540a));
	WR(m->ctx, 0, vt), m->root = MC("CALayer", "layer");
	MV1(m->root, "setBounds:", CGRect, CGRectMake(0, 0, 1440, 24));
	for (i = 0; i < 6; i++)
		m->l[i] = MC("CALayer", "layer"),
		MV1(m->root, "addSublayer:", id, m->l[i]);
	set_layers(m, hid, op2), WR(m->ctx, o[0], m->root);
	for (i = 0; i < 4; i++)
		WR(m->ctx, o[1 + i], m->l[i]);
	m->aux[0] = m->l[4], p = m->aux, WR(m->ctx, o[5], p);
	p = m->sp, WR(m->ctx, o[6], p), WR(m->ow, 0x220, sc);
	p = m->ow, WR(m->sp, 0x58, p), p = m->ctx, WR(m->sp, 0xc8, p);
}
static void
cmd_run(const char *cmd, char *b, size_t cap)
{
	const char *err = NULL;
	FILE *fp = b ? tmpfile() : NULL;
	CHECK((!b || fp) && mkd_style_cmd(cmd, fp, &err) == 1 && !err);
	if (fp)
		rewind(fp), memset(b, 0, cap),
			CHECK(fread(b, 1, cap - 1, fp) > 0), fclose(fp);
}
static void
chk_restored(unsigned mask, const int hid[2][5], const double op[2])
{
	int i, k;
	FORK(mask, k)
	{
		CHECK(!SUB(ms[k].root, "style") &&
		      NEAR(OP(ms[k].l[2]), op[k]));
		for (i = 0; i < 5; i++)
			CHECK(HID(&ms[k], i) == hid[k][i]);
	}
}
static void *
race_worker(void *arg)
{
	struct wjob *j = (struct wjob *)arg;
	struct mock *m = &ms[j->kind];
	CGRect r1 = { { 1, 2 }, { 3, 4 } }, r2 = { { 5, 6 }, { 7, 8 } };
	CGRect rr = { { 0, 0 }, { 1600, 32 } };
	void *pool = objc_autoreleasePoolPush();
	if (j->op == 0)
		FN(j->env, UpdFn, j->kind * 3)(m->ctx, m->sp, 0x1234u, m->ow,
		                               1, 0, 1, 0, 1, 0, &r1, &r2);
	else if (j->op == 1)
		FN(j->env, RshFn, j->kind * 3 + 1)(m->ctx, rr, 2.0f, 180u, 1,
		                                   1.5, m->sp);
	else
		FN(j->env, PktFn, j->kind * 3 + 2)(m->ctx, 1);
	return objc_autoreleasePoolPop(pool), NULL;
}
static void
race_run(const struct mkd_style_test_env *env, int mode, int n, int k0,
         int o0, int k1, int o1)
{
	struct wjob j[2] = { { env, k0, o0 }, { env, k1, o1 } };
	pthread_t th[2];
	int i;
	__atomic_store_n(&R.mode, 0, __ATOMIC_RELEASE);
	cmd_run("style-set {\"bg\":\"#1e2228\",\"blur\":8}", NULL, 0);
	R.in = R.go = 0, __atomic_store_n(&R.mode, mode, __ATOMIC_RELEASE);
	for (i = 0; i < n; i++)
		CHECK(!pthread_create(&th[i], NULL, race_worker, &j[i]));
	if (mode == 3)
		while (!__atomic_load_n(&R.in, __ATOMIC_ACQUIRE))
			;
	else {
		pthread_mutex_lock(&R.lk);
		while (R.in < n)
			pthread_cond_wait(&R.cv, &R.lk);
		pthread_mutex_unlock(&R.lk);
	}
	cmd_run("style-restore", NULL, 0);
	if (mode != 3) {
		pthread_mutex_lock(&R.lk), R.go = 1;
		pthread_cond_broadcast(&R.cv), pthread_mutex_unlock(&R.lk);
	}
	for (i = 0; i < n; i++)
		CHECK(!pthread_join(th[i], NULL));
	CHECK(!mkd_style_installed()), chk_restored(3u, H0, OP0);
}
static void
run_cycle(unsigned mask)
{
	static const void *const impl[8] = {
		(const void *)i_u0, (const void *)i_r0, (const void *)i_p,
		(const void *)i_u1, (const void *)i_r1, (const void *)i_p,
		(const void *)i_d,  (const void *)i_k
	};
	struct mkd_style_test_env env = { { 0 }, { { 0 } }, f_walk, f_sr,
	                                   f_rb,  f_sh,      f_op };
	const char *err = NULL;
	char rep[512], exp[128];
	id stl[2] = { NULL, NULL }, bl;
	unsigned nk = (mask & 1u) + ((mask >> 1) & 1u), nh = nk * 3u + 2u,
		 cnt = 0, cu = 0, cr = 0, cp = 0;
	uint8_t props[0x20] = { 0 };
	CGRect r1 = { { 1, 2 }, { 3, 4 } }, r2 = { { 5, 6 }, { 7, 8 } };
	CGRect rr = { { 0, 0 }, { 1728, 37 } },
	       dr = { { 0, 0 }, { 1440, 24 } }, sf;
	void *pool = objc_autoreleasePoolPush();
	int i, k;
	memset(&T, 0, sizeof(T)), wmask = mask;
	for (i = 0; i < 8; i++)
		if (i >= 6 || (mask & (1u << (i / 3))))
			env.sites[i] = stub(impl[i], env.orig[i]);
	for (i = 0; i < 2; i++)
		mk_ctx(&ms[i], env.sites[i * 3], i, H0[i], OP0[i]);
	mk_ctx(&ms[2], NULL, 0, H0[0], OP0[0]), mkd_style_test_bind(&env);
	for (k = 0; k < 2; k++)
		CHECK(mkd_style_ctx_kind(ms[k].ctx) ==
		      ((mask & (1u << k)) ? k : -1));
	CHECK(mkd_style_ctx_kind(ms[2].ctx) < 0);
	cmd_run("style-status", rep, sizeof(rep));
	snprintf(exp, sizeof(exp), "style native (0/%u hooks", nh);
	CHECK(!mkd_style_installed() && strstr(rep, exp));
	cmd_run("style-set {\"bg\":\"#1e2228\",\"blur\":12,\"radius\":4,"
	        "\"border\":\"#ffffff33\"}",
	        rep, sizeof(rep));
	snprintf(exp, sizeof(exp),
	         "style active (%u/%u hooks, %u context(s), dark=1", nh, nh,
	         nk);
	CHECK(strstr(rep, exp) && mkd_style_installed() &&
	      T.n[7] == nk + 1u && T.rfl == 0x41u && T.n[8] == 1 && !T.n[9] &&
	      !T.n[10] && T.n[5] == nk && T.n[6] == nk &&
	      !SUB(ms[2].root, "style"));
	FORK(mask, k)
	{
		stl[k] = fsub(ms[k].root, "makde.menubar.style", &cnt);
		bl = SUB(stl[k], "blur");
		for (i = 0; i < 5; i++)
			CHECK(HID(&ms[k], i));
		CHECK(NEAR(OP(ms[k].l[2]), 0) && stl[k] && cnt == 1 &&
		      mkd_at(MID(ms[k].root, "sublayers"), 0) == stl[k] &&
		      NEAR(MD(stl[k], "contentsScale"), 2) &&
		      NEAR(MD(stl[k], "cornerRadius"), 4) &&
		      MB(stl[k], "masksToBounds") && bl &&
		      SUB(stl[k], "fill") && SUB(stl[k], "border") &&
		      mkd_count(MID(bl, "filters")) == 1 &&
		      RESP(bl, "isWindowServerAware",
		           MB(bl, "isWindowServerAware")) &&
		      RESP(bl, "scale", NEAR(MD(bl, "scale"), 1.0)));
		FN(&env, UpdFn, k * 3)(ms[k].ctx, ms[k].sp, 0x1234u, ms[k].ow,
		                       1, 0, 1, 0, 1, 0, &r1, &r2);
		FN(&env, RshFn, k * 3 + 1)(ms[k].ctx, rr, 2.0f, 180u, 1, 1.5,
		                           ms[k].sp);
		MV1(ms[k].l[2], "setHidden:", BOOL, NO);
		FN(&env, PktFn, k * 3 + 2)(ms[k].ctx, 1);
		sf = mkd_frame(stl[k]);
		CHECK(T.n[0] == ++cu && T.ub5 && !T.ub6 && T.ur1 == &r1 &&
		      T.ur2 == &r2 && T.n[1] == ++cr && T.rnt == 180u &&
		      NEAR(T.rd, 1.5) && T.rsp == ms[k].sp &&
		      NEAR(sf.size.width, 1728) && NEAR(sf.size.height, 37) &&
		      !T.n[2] && HID(&ms[k], 2) && HID(&ms[k], 3));
	}
	props[0x18] = 0x25u, FN(&env, UndFn, 6)(ms[0].sp, props);
	CHECK(T.n[3] == 1 && T.ufl == 0x24u && props[0x18] == 0x25u &&
	      FN(&env, DrkFn, 7)(ms[0].sp, dr) == 1 && !T.n[4]);
	cmd_run("style-set "
	        "{\"bg\":\"#f5f5f5\",\"blur\":0,\"border\":\"none\"}",
	        rep, sizeof(rep));
	FORK(mask, k)
	CHECK(fsub(ms[k].root, "makde.menubar.style", &cnt) == stl[k] &&
	      cnt == 1 && !SUB(stl[k], "blur") && !SUB(stl[k], "border"));
	CHECK(FN(&env, DrkFn, 7)(ms[0].sp, dr) == 0 && !T.n[4]);
	cmd_run("style-restore", rep, sizeof(rep));
	snprintf(exp, sizeof(exp), "style native (0/%u hooks", nh);
	CHECK(strstr(rep, exp) && !mkd_style_installed() && !T.n[9] &&
	      !T.n[10]);
	chk_restored(mask, H0, OP0);
	for (i = 0; i < 8; i++)
		if (env.sites[i])
			CHECK(!memcmp(env.sites[i], env.orig[i], 16));
	FORK(mask, k)
	FN(&env, PktFn, k * 3 + 2)(ms[k].ctx, 1), cp++;
	FN(&env, UndFn, 6)(ms[0].sp, props);
	CHECK(T.n[2] == cp && T.n[3] == 2 && T.ufl == 0x25u &&
	      FN(&env, DrkFn, 7)(ms[0].sp, dr) == 7 && T.n[4] == 1 &&
	      NEAR(T.krc.size.width, 1440));
	if (mask == 3u) {
		race_run(&env, 1, 2, 0, 0, 1, 1);
		CHECK(FN(&env, DrkFn, 7)(ms[0].sp, dr) == 7);
		race_run(&env, 2, 1, 0, 2, 0, 0);
		for (i = 0; i < 24; i++)
			race_run(&env, 3, 1, i & 1, 0, 0, 0);
		__atomic_store_n(&R.mode, 0, __ATOMIC_RELEASE);
	}
	FORK(mask, k)
	set_layers(&ms[k], H1[k], OP1[k]);
	cmd_run("style-set {\"bg\":\"#111\"}", NULL, 0);
	CHECK(!mkd_style_retire(&err) && !err && !mkd_style_installed());
	chk_restored(mask, H1, OP1);
	mkd_style_test_reset();
	for (i = 0; i < 8; i++)
		if (env.sites[i])
			CHECK(!munmap(env.sites[i], vm_page_size));
	objc_autoreleasePoolPop(pool);
}
int
main(void)
{
	static const char bad[] =
		"\0notjson\0{\0{\"bg\":\"#12345\"}\0{\"bg\":\"#zzzzzz\"}\0"
		"{\"bg\":[0.1,0.2]}\0{\"bg\":[0.1,0.2,300]}\0"
		"{\"opacity\":1.5}\0{\"opacity\":-0.1}\0{\"height\":10}\0"
		"{\"height\":80}\0{\"radius\":-1}\0{\"radius\":40}\0"
		"{\"blur\":-2}\0{\"blur\":200}\0{\"borderWidth\":12}\0"
		"{\"dark\":\"yes\"}\0{\"bg\":\"#000\"}\n\0"
		"{\"assets\":\"relative/path\"}\0{\"assets\":\"/tmp/../"
		"etc\"}\0"
		"{\"bg\":\"#000\"} trailing\0\1";
	struct mkd_style_cfg c;
	const char *err = NULL, *p;
	const uint32_t *stxt = NULL;
	size_t scnt = 0;
	CHECK(PJ("{}") && !err && c.dark == 1 && NEAR(c.bg[0], 0.16) &&
	      NEAR(EA, 1));
	CHECK(PJ("{\"bg\":\"#fff\",\"blur\":true,\"radius\":6,\"height\":28,"
	         "\"accent\":[61,174,233],\"fg\":\"#101010\",\"extra\":{\"k\":"
	         "1}}") &&
	      !c.dark && NEAR(c.bg[0], 1) && NEAR(c.blur, 15) &&
	      NEAR(EA, 0.85) && NEAR(c.radius, 6) && NEAR(c.height, 28) &&
	      NEAR(c.border[3], 0.12));
	CHECK(PJ("{\"bg\":\"#20304080\",\"border\":\"none\",\"dark\":"
	         "false}") &&
	      !c.dark && c.dark_explicit && NEAR(EA, 128.0 / 255.0) &&
	      NEAR(c.border[3], 0));
	CHECK(PJ("{\"background\":[0.1,0.2,0.3,0.9],\"opacity\":0.65,"
	         "\"border\":\"#abcdef\",\"borderWidth\":2,\"dark\":1,"
	         "\"assets\":\"/tmp/mkd-menubar-assets-501\"}") &&
	      c.dark && NEAR(EA, 0.65) && NEAR(c.border_width, 2) &&
	      NEAR(c.border[0], 0xab / 255.0) &&
	      !strcmp(c.assets, "/tmp/mkd-menubar-assets-501") &&
	      NEAR(c.radius, 0));
	for (p = bad; *p != 1; p += strlen(p) + 1) {
		err = NULL;
		CHECKF(!PJ(p) && err, "FAIL: bad JSON: %s", p);
	}
	err = NULL;
	CHECKF(mkd_style_verify_skylight(&err), "FAIL: SkyLight: %s",
	       err ? err : "unknown");
	err = NULL;
	CHECKF(mkd_sky_text(&stxt, &scnt, &err), "FAIL: SkyLight text: %s",
	       err ? err : "unknown");
	CHECKF(!(err = mkd_server_popup_verify(stxt, scnt)),
	       "FAIL: SkyLight popup: %s", err);
	run_cycle(1u), run_cycle(2u), run_cycle(3u);
	puts("PASS: menu-bar style JSON, SkyLight QFA/Solarium contract, "
	     "mixed hooks, restore race and layer tree verified");
	return 0;
}
