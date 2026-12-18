#include "helpers.h"
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <mach-o/dyld.h>
#include <mach/mach.h>
#include <math.h>
#include <notify.h>
#include <objc/message.h>
#include <poll.h>
#include <pthread.h>
#include <ptrauth.h>
#include <spawn.h>
#include <sys/mman.h>
#include "../src/menubar/popup-anchor-shm.h"
#include "../src/menubar/code-page.h"
#include "../src/menubar/reveal-state.h"
#include "../src/menubar/server-popup.h"
#include "../src/menubar/server-sky.h"
#include "../src/menubar/server-style.h"
#include "../src/objc.h"

extern char **environ;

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

/* Hidden server-sky test seams (absorbed from menu-context.c). */
struct TestResume {
	const CGRect *rect;
	uintptr_t epilogue;
};
extern struct TestResume s_cp(void *sp, void *out_t, double reveal);
extern int s_va(uint8_t *sp);
extern void mkd_sky_rhead_clear(void);
extern void mkd_sky_rhead_prune(void *const *live, size_t cnt);
extern int mkd_sky_rhead_get(void *sp, double *amt);
extern size_t mkd_sky_rhead_len(void);
extern void mkd_sky_test_bind(double (*h)(void *), CGRect (*b)(void *),
                              float (*o)(void *), int (*s)(void *),
                              void (*w)(void *, void (^)(void *, void *)),
                              void **vs, void **cs);
extern unsigned long mkd_sky_rpost(void);

struct mkd_server_popup_test_env {
	volatile struct mkd_ws_popup_anchor *shm;
	void *order_cont, *shape_cont, *move_cont, *tap_cont, *send_cont;
	void *win_by_id, *conn_by_id, *win_bounds, *region_bounds;
	void *accum_group, *post_move, *sched_move, *freeze, *thaw;
};
extern void
mkd_server_popup_test_bind(const struct mkd_server_popup_test_env *env);
extern int mkd_server_popup_test_order(void *conn, const uint32_t *wids,
                                       const int *ops,
                                       const uint32_t *rel_wids,
                                       uint32_t count);
extern int mkd_server_popup_test_move(void *conn, const uint32_t *wids,
                                      uint32_t count, float dx, float dy);
extern int mkd_server_popup_test_shape(void *win, void *r1, void *r2,
                                       int flags);
extern void mkd_server_popup_test_tap(void *tap, void *ev);
extern void mkd_server_popup_test_send(void *ev, void *conn);
extern void mkd_server_popup_test_flush(int order_out);
extern void mkd_server_popup_test_state(uint32_t *root_wid, uint64_t *root_seq,
                                        uint64_t *root_ordered_seq,
                                        int *vis_valid, int *held);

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

/* --- Absorbed menu-context & exhaustive reveal grid fixtures --- */

static unsigned char ctx_spaces[3][0x140];
static unsigned char sess0[0x30], sess1[0xe8], sess2[0x250], sess3[0xf0];
static void *vsess_root;
static int fake_queue, fake_stat;
static unsigned descheduled, ops_destroyed;
static void *ops_expected, *desched_space;
static uint32_t status_space[0x140 / sizeof(uint32_t)];
static unsigned status_calls;
static void *status_vtable[2];

static double
fake_h(void *sp)
{
	(void)sp;
	return 24.0;
}

static CGRect
fake_b(void *sp)
{
	(void)sp;
	return CGRectMake(0.0, 0.0, 1440.0, 24.0);
}

static float
fake_o(void *sp)
{
	(void)sp;
	return 24.0f;
}

static int
fake_s(void *sp)
{
	(void)sp;
	return fake_stat;
}

static void
fake_w(void *sp, void (^visit)(void *, void *))
{
	(void)sp;
	(void)visit;
}

static void
set_space_reveal(unsigned char sp[0x140], double v)
{
	memcpy(sp + 0x80, &v, sizeof(v));
}

static void
set_reveal_lim(double lim)
{
	memcpy(sess3 + 0xe0, &lim, sizeof(lim));
}

static void
setup_chain_depth(int depth)
{
	void *p1 = sess1, *p2 = sess2, *p3 = sess3;

	memset(sess0, 0, sizeof(sess0));
	memset(sess1, 0, sizeof(sess1));
	memset(sess2, 0, sizeof(sess2));
	memset(sess3, 0, sizeof(sess3));
	/* depth 0: root NULL; 1: hop1 NULL; 2: hop2 NULL;
	 * 3: hop3 NULL; 4: complete valid chain. */
	if (depth >= 1)
		vsess_root = sess0;
	else
		vsess_root = NULL;
	if (depth >= 2)
		memcpy(sess0 + 0x20, &p1, sizeof(p1));
	if (depth >= 3)
		memcpy(sess1 + 0xd8, &p2, sizeof(p2));
	if (depth >= 4)
		memcpy(sess2 + 0x240, &p3, sizeof(p3));
}

static void
check_reveal_point(int cs, int depth, double lim, double raw)
{
	double amt = -1.0, want;
	unsigned long p0;
	int want_nan;

	setup_chain_depth(depth);
	set_reveal_lim(lim);
	set_space_reveal(ctx_spaces[0], raw);
	mkd_sky_rhead_clear();
	p0 = mkd_sky_rpost();
	s_cp(ctx_spaces[0], NULL, 0.0);
	CHECK(mkd_sky_rpost() == p0 + 1);
	CHECK(mkd_sky_rhead_len() == 1);
	CHECK(mkd_sky_rhead_get(ctx_spaces[0], &amt));
	if (!cs) {
		want = raw;
		want_nan = 0;
	} else if (depth < 4) {
		want = 0.0;
		want_nan = 0;
	} else if (isnan(lim)) {
		want = NAN;
		want_nan = 1;
	} else {
		want = raw < lim ? raw : lim;
		want_nan = 0;
	}
	if (want_nan) {
		CHECK(isnan(amt));
		CHECK(s_va(ctx_spaces[0]) == 0);
		return;
	}
	CHECK(amt == want);
	CHECK(s_va(ctx_spaces[0]) == (want > 0.0));
	p0 = mkd_sky_rpost();
	s_cp(ctx_spaces[0], NULL, 0.0);
	CHECK(mkd_sky_rpost() == p0);
	if (cs && depth == 4 && raw >= lim && raw < 1.0) {
		set_space_reveal(ctx_spaces[0], 1.0);
		s_cp(ctx_spaces[0], NULL, 0.0);
		CHECK(mkd_sky_rpost() == p0);
	}
}

static int
run_reveal_recipient(void)
{
	const char *fence = getenv("MKD_REVEAL_FENCE");
	dispatch_queue_t q = dispatch_queue_create("mkd.test.reveal", NULL);
	dispatch_semaphore_t rsem = dispatch_semaphore_create(0);
	dispatch_semaphore_t fsem = dispatch_semaphore_create(0);
	__block uint32_t rev_cnt = 0;
	int rtok = -1, ftok = -1;
	char cmd;

	CHECK(fence && *fence && q && rsem && fsem);
	CHECK(notify_register_dispatch("org.makde.panel.reveal", &rtok, q,
	                               ^(int t) {
					 (void)t;
					 rev_cnt++;
					 dispatch_semaphore_signal(rsem);
				       }) == NOTIFY_STATUS_OK);
	CHECK(notify_register_dispatch(fence, &ftok, q, ^(int t) {
		(void)t;
		dispatch_semaphore_signal(fsem);
	      }) == NOTIFY_STATUS_OK);
	CHECK(write(STDOUT_FILENO, "R", 1) == 1);
	while (read(STDIN_FILENO, &cmd, 1) == 1) {
		__block uint32_t snap = 0;

		if (cmd == 'W') {
			CHECK(dispatch_semaphore_wait(
				      rsem,
				      dispatch_time(DISPATCH_TIME_NOW,
				                    5LL * NSEC_PER_SEC)) == 0);
		} else if (cmd == 'S') {
			CHECK(dispatch_semaphore_wait(
				      fsem,
				      dispatch_time(DISPATCH_TIME_NOW,
				                    5LL * NSEC_PER_SEC)) == 0);
		} else {
			break;
		}
		dispatch_sync(q, ^{
		  snap = rev_cnt;
		});
		test_fd_transfer(STDOUT_FILENO, &snap, sizeof(snap), 1);
	}
	notify_cancel(rtok);
	notify_cancel(ftok);
	dispatch_release(fsem);
	dispatch_release(rsem);
	dispatch_release(q);
	return 0;
}

static uint32_t
reveal_child_cmd(int wfd, int rfd, char cmd)
{
	struct pollfd pfd = { rfd, POLLIN, 0 };
	uint32_t cnt = 0;

	CHECK(write(wfd, &cmd, 1) == 1);
	CHECK(poll(&pfd, 1, 5000) == 1);
	test_fd_transfer(rfd, &cnt, sizeof(cnt), 0);
	return cnt;
}

static void
check_reveal_cross_process(void)
{
	char self_path[PATH_MAX], fence[96];
	uint32_t psz = (uint32_t)sizeof(self_path);
	int in_p[2], out_p[2];
	posix_spawn_file_actions_t fa;
	char *args[3];
	pid_t pid;
	struct pollfd pfd;
	char ready = 0;
	unsigned long p0;
	void *live[1];

	CHECK(_NSGetExecutablePath(self_path, &psz) == 0);
	snprintf(fence, sizeof(fence), "org.makde.test.reveal.fence.%d",
	         (int)getpid());
	CHECK(setenv("MKD_REVEAL_FENCE", fence, 1) == 0);
	CHECK(pipe(in_p) == 0 && pipe(out_p) == 0);
	CHECK(posix_spawn_file_actions_init(&fa) == 0 &&
	      posix_spawn_file_actions_adddup2(&fa, in_p[0], STDIN_FILENO) ==
	              0 &&
	      posix_spawn_file_actions_adddup2(&fa, out_p[1], STDOUT_FILENO) ==
	              0 &&
	      posix_spawn_file_actions_addclose(&fa, in_p[0]) == 0 &&
	      posix_spawn_file_actions_addclose(&fa, in_p[1]) == 0 &&
	      posix_spawn_file_actions_addclose(&fa, out_p[0]) == 0 &&
	      posix_spawn_file_actions_addclose(&fa, out_p[1]) == 0);
	args[0] = self_path;
	args[1] = "--reveal-recipient";
	args[2] = NULL;
	CHECK(posix_spawn(&pid, self_path, &fa, NULL, args, environ) == 0);
	posix_spawn_file_actions_destroy(&fa);
	close(in_p[0]);
	close(out_p[1]);
	pfd = (struct pollfd){ out_p[0], POLLIN, 0 };
	CHECK(poll(&pfd, 1, 5000) == 1 && read(out_p[0], &ready, 1) == 1 &&
	      ready == 'R');

	setup_chain_depth(4);
	fake_stat = 0;
	mkd_sky_rhead_clear();
	p0 = mkd_sky_rpost();

	/* 0 -> 0.5 -> 1.0 -> 0.0 transitions fire; unchanged duplicates
	 * suppress. */
	set_space_reveal(ctx_spaces[0], 0.0);
	s_cp(ctx_spaces[0], NULL, 0.0);
	CHECK(mkd_sky_rpost() == p0 + 1);
	CHECK(reveal_child_cmd(in_p[1], out_p[0], 'W') == 1);
	s_cp(ctx_spaces[0], NULL, 0.0);
	CHECK(mkd_sky_rpost() == p0 + 1);

	set_space_reveal(ctx_spaces[0], 0.5);
	s_cp(ctx_spaces[0], NULL, 0.0);
	CHECK(mkd_sky_rpost() == p0 + 2);
	CHECK(reveal_child_cmd(in_p[1], out_p[0], 'W') == 2);
	s_cp(ctx_spaces[0], NULL, 0.0);
	CHECK(mkd_sky_rpost() == p0 + 2);

	set_space_reveal(ctx_spaces[0], 1.0);
	s_cp(ctx_spaces[0], NULL, 0.0);
	CHECK(mkd_sky_rpost() == p0 + 3);
	CHECK(reveal_child_cmd(in_p[1], out_p[0], 'W') == 3);
	s_cp(ctx_spaces[0], NULL, 0.0);
	CHECK(mkd_sky_rpost() == p0 + 3);

	set_space_reveal(ctx_spaces[0], 0.0);
	s_cp(ctx_spaces[0], NULL, 0.0);
	CHECK(mkd_sky_rpost() == p0 + 4);
	CHECK(reveal_child_cmd(in_p[1], out_p[0], 'W') == 4);

	/* Multi-space + duplicate suppression + space pruning re-fires. */
	set_space_reveal(ctx_spaces[1], 0.5);
	s_cp(ctx_spaces[1], NULL, 0.0);
	CHECK(mkd_sky_rpost() == p0 + 5);
	CHECK(reveal_child_cmd(in_p[1], out_p[0], 'W') == 5);
	s_cp(ctx_spaces[1], NULL, 0.0);
	CHECK(mkd_sky_rpost() == p0 + 5);

	live[0] = ctx_spaces[0];
	mkd_sky_rhead_prune(live, 1);
	CHECK(mkd_sky_rhead_len() == 1);
	s_cp(ctx_spaces[1], NULL, 0.0);
	CHECK(mkd_sky_rpost() == p0 + 6);
	CHECK(reveal_child_cmd(in_p[1], out_p[0], 'W') == 6);
	s_cp(ctx_spaces[1], NULL, 0.0);
	CHECK(mkd_sky_rpost() == p0 + 6);

	CHECK(notify_post(fence) == NOTIFY_STATUS_OK);
	CHECK(reveal_child_cmd(in_p[1], out_p[0], 'S') == 6);

	close(in_p[1]);
	close(out_p[0]);
	CHECK(test_wait_pid(pid) == 0);
	unsetenv("MKD_REVEAL_FENCE");
	mkd_sky_rhead_clear();
}

static void
check_reveal_travel_grid(void)
{
	static const double as[] = { -0.1, 0.0, 0.25, 0.5, 1.0, 1.5, NAN };
	static const double hs[] = { 24.0, 37.0 };
	static const double cs[] = { 0.0, 24.0, 37.0, 48.0, NAN };
	static const float ms[] = { 0.0f, 24.0f, 37.0f, 48.0f, NAN };
	size_t hi, ci, mi, ai;
	int s;

	for (hi = 0; hi < TEST_LEN(hs); hi++) {
		double h = hs[hi];

		for (ci = 0; ci < TEST_LEN(cs); ci++) {
			double c = cs[ci];

			for (mi = 0; mi < TEST_LEN(ms); mi++) {
				float m = ms[mi];
				int both_nan = isnan(c) && isnan(m);
				double cm = isnan(m) ? c :
				            isnan(c) || c > (double)m ?
				                       (double)m :
				                       c;
				double prev = INFINITY;

				for (s = 0; s <= 1; s++) {
					for (ai = 0; ai < TEST_LEN(as); ai++) {
						double a = as[ai];
						double ea = s ? 1.0 : a;
						double got = mkd_reveal_travel(
							a, h, c, m, s);

						if (!(ea >= 0.0 &&
						      ea <= 1.0)) {
							CHECK(got == 0.0);
							continue;
						}
						if (both_nan) {
							CHECK(isnan(got));
							continue;
						}
						CHECK(got == round((1.0 - ea) *
						                   (h + cm)));
						if (ea == 1.0)
							CHECK(got == 0.0);
						if (!s && a >= 0.0 &&
						    a <= 1.0) {
							CHECK(got <= prev);
							prev = got;
						}
					}
				}
			}
		}
	}
}

static void
check_reveal_grid(void)
{
	static const double lims[] = { 0.0, 0.25, 1.0, NAN };
	static const double raws[] = { 0.0, 0.5, 1.0 };
	void *live[1];
	double amt = -1.0;
	unsigned long p0;
	int cs, depth;
	size_t li, ri, grid_cases = 0;

	check_reveal_travel_grid();

	mkd_sky_rhead_clear();
	mkd_sky_test_bind(fake_h, fake_b, fake_o, fake_s, fake_w, &vsess_root,
	                  NULL);

	/* Exhaustive Cartesian grid:
	 * c_s in {0,1} x lim in {0, 0.25, 1, NaN} x raw in {0, 0.5, 1}
	 * x null_chain_depth in {0..4}. */
	for (cs = 0; cs <= 1; cs++) {
		fake_stat = cs;
		for (depth = 0; depth <= 4; depth++)
			for (li = 0; li < TEST_LEN(lims); li++)
				for (ri = 0; ri < TEST_LEN(raws); ri++) {
					check_reveal_point(cs, depth, lims[li],
					                   raws[ri]);
					grid_cases++;
				}
	}
	CHECK(grid_cases == 120);

	/* Prune dead spaces & reload clear invariant. */
	setup_chain_depth(4);
	fake_stat = 0;
	mkd_sky_rhead_clear();
	set_space_reveal(ctx_spaces[0], 0.25);
	set_space_reveal(ctx_spaces[1], 0.50);
	set_space_reveal(ctx_spaces[2], 1.00);
	s_cp(ctx_spaces[0], NULL, 0.0);
	s_cp(ctx_spaces[1], NULL, 0.0);
	s_cp(ctx_spaces[2], NULL, 0.0);
	CHECK(mkd_sky_rhead_len() == 3);
	live[0] = ctx_spaces[1];
	mkd_sky_rhead_prune(live, 1);
	CHECK(mkd_sky_rhead_len() == 1);
	CHECK(!mkd_sky_rhead_get(ctx_spaces[0], NULL));
	CHECK(mkd_sky_rhead_get(ctx_spaces[1], &amt) && amt == 0.50);
	CHECK(!mkd_sky_rhead_get(ctx_spaces[2], NULL));

	p0 = mkd_sky_rpost();
	mkd_sky_rhead_clear();
	CHECK(mkd_sky_rhead_len() == 0);
	CHECK(!mkd_sky_rhead_get(ctx_spaces[1], NULL));
	s_cp(ctx_spaces[1], NULL, 0.0);
	CHECK(mkd_sky_rpost() == p0 + 1 && mkd_sky_rhead_len() == 1);
	CHECK(mkd_sky_rhead_get(ctx_spaces[1], &amt) && amt == 0.50);
	mkd_sky_rhead_clear();

	check_reveal_cross_process();
}

static void
ctx_walk(void (^visit)(void *))
{
	unsigned i;

	visit(NULL);
	for (i = 0; i < 3; i++)
		visit(ctx_spaces[i]);
}

static void
fake_debounce(void *space, double delay)
{
	(void)space;
	(void)delay;
}

static void
fake_deschedule(void *queue, void (*debounce)(void *, double), void *space)
{
	CHECK(queue == &fake_queue);
	CHECK(debounce == fake_debounce);
	desched_space = space;
	descheduled++;
}

static void
ops_destroy(void *context)
{
	CHECK(context == ops_expected);
	ops_destroyed++;
	free(context);
}

static void **
make_ctx(void *vtable[2])
{
	void **ctx_mem = calloc(2, sizeof(void *));
	void *fn_ptr;

	CHECK(ctx_mem);
	fn_ptr = ptrauth_strip((void *)ops_destroy,
	                       ptrauth_key_function_pointer);
	vtable[0] = NULL;
	vtable[1] = ptrauth_sign_unauthenticated(
		fn_ptr, ptrauth_key_function_pointer,
		ptrauth_blend_discriminator(&vtable[1], 0xab42));
	ctx_mem[0] = ptrauth_sign_unauthenticated(
		(void *)vtable, ptrauth_key_process_independent_data,
		ptrauth_blend_discriminator(ctx_mem, 0x540a));
	return ctx_mem;
}

static void
status_patch(uint32_t *site, const uint32_t *words, size_t count)
{
	CHECK(!mkd_code_page_patch(site, words, count, NULL));
}

static void
status_dtor(void *ctx)
{
	CHECK(status_space[0] == ++status_calls);
	free(ctx);
}

static void
install_status_ctx(void)
{
	void **ctx = calloc(2, sizeof(void *));
	void *fn = ptrauth_strip((void *)status_dtor,
	                         ptrauth_key_function_pointer);

	CHECK(ctx);
	status_vtable[0] = NULL;
	status_vtable[1] = ptrauth_sign_unauthenticated(
		fn, ptrauth_key_function_pointer,
		ptrauth_blend_discriminator(&status_vtable[1], 0xab42));
	ctx[0] = ptrauth_sign_unauthenticated(
		(void *)status_vtable, ptrauth_key_process_independent_data,
		ptrauth_blend_discriminator(ctx, 0x540a));
	memcpy((unsigned char *)status_space + 0xc8, &ctx, sizeof(ctx));
}

static void
check_status_code_hook(struct mkd_menu_context_ops *ops)
{
	/* pacibsp; ldr w8,[x0]; add w8,w8,#1; str w8,[x0]; retab. */
	const uint32_t original[] = { 0xd503237f, 0xb9400008, 0x11000508,
	                              0xb9000008, 0xd65f0fff };
	struct mkd_menu_status state = { 1, 0, 0, ops };
	uint32_t *site = mmap(NULL, vm_page_size, PROT_READ | PROT_WRITE,
	                      MAP_PRIVATE | MAP_ANON, -1, 0);
	void (*call)(void *);

	CHECK(site != MAP_FAILED);
	memcpy(site, original, sizeof(original));
	CHECK(!mprotect(site, vm_page_size, PROT_READ | PROT_EXEC));
	call = ptrauth_sign_unauthenticated((void *)site,
	                                    ptrauth_key_function_pointer, 0);
	CHECK(!mkd_menu_status_hooked(site) &&
	      !mkd_menu_status_hook(site, original, &state, status_patch) &&
	      mkd_menu_status_hook_owns(site));
	install_status_ctx();
	call(status_space);
	CHECK(state.contexts == 1 && status_calls == 1);
	CHECK(!mkd_menu_status_hook(site, original, &state, status_patch));
	install_status_ctx();
	call(status_space);
	CHECK(state.contexts == 2 && status_calls == 2);
	status_patch(site, original, 4);
	CHECK(!mkd_menu_status_hooked(site) &&
	      !memcmp(site, original, sizeof(original)));
	call(status_space);
	CHECK(status_space[0] == 3 && status_calls == 2 &&
	      state.contexts == 2 && !munmap(site, vm_page_size));
}

static void
run_menu_context_suite(void)
{
	unsigned char expected[sizeof(ctx_spaces[0])];
	void *vtable[2], **ctx_mem, *output = ctx_spaces;
	struct mkd_menu_context_ops ops = {
		&fake_queue,
		fake_debounce,
		fake_deschedule,
	};
	unsigned i;

	CHECK(mkd_menu_context_count(ctx_walk) == 0);
	ctx_mem = make_ctx(vtable);
	ops_expected = ctx_mem;
	memcpy(ctx_spaces[0] + 0xc8, &ctx_mem, sizeof(ctx_mem));
	CHECK(mkd_menu_context_count(ctx_walk) == 1);

	memcpy(ctx_spaces[0] + 0x58, &output, sizeof(output));
	memcpy(expected, ctx_spaces[0], sizeof(expected));
	CHECK(!mkd_menu_context_clear_ops(ctx_spaces[0], &ops));
	CHECK(!memcmp(expected, ctx_spaces[0], sizeof(expected)) &&
	      !ops_destroyed && !descheduled);

	memset(ctx_spaces[0] + 0x58, 0, sizeof(output));
	ctx_spaces[0][0xb3] = 1;
	memcpy(expected, ctx_spaces[0], sizeof(expected));
	CHECK(!mkd_menu_context_clear_ops(ctx_spaces[0], &ops));
	CHECK(!memcmp(expected, ctx_spaces[0], sizeof(expected)) &&
	      !ops_destroyed && !descheduled);

	ctx_spaces[0][0xb3] = 0;
	CHECK(!mkd_menu_context_clear_ops(ctx_spaces[0], NULL));
	CHECK(!mkd_menu_context_clear_ops(NULL, &ops));

	for (i = 0; i < 3; i++) {
		if (i) {
			ctx_mem = make_ctx(vtable);
			ops_expected = ctx_mem;
			memcpy(ctx_spaces[0] + 0xc8, &ctx_mem,
			       sizeof(ctx_mem));
		}
		ctx_spaces[0][0xb7] = 1;
		desched_space = NULL;
		CHECK(mkd_menu_context_clear_ops(ctx_spaces[0], &ops));
		CHECK(descheduled == i + 1 && desched_space == ctx_spaces[0] &&
		      ctx_spaces[0][0xb7] == 0);
		CHECK(ops_destroyed == i + 1);
		CHECK(!mkd_menu_context_count(ctx_walk));
		CHECK(!mkd_menu_context_clear_ops(ctx_spaces[0], &ops));
	}
	check_reveal_grid();
	check_status_code_hook(&ops);
}

/* --- Deterministic two-phase condvar barrier & style tests --- */

static void
race_pt(int want)
{
	int m = __atomic_load_n(&R.mode, __ATOMIC_ACQUIRE);

	if (m != want)
		return;
	pthread_mutex_lock(&R.lk);
	R.in++;
	pthread_cond_broadcast(&R.cv);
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
race_run(const struct mkd_style_test_env *env, int mode, int n, int k0, int o0,
         int k1, int o1)
{
	struct wjob j[2] = { { env, k0, o0 }, { env, k1, o1 } };
	pthread_t th[2];
	int i;

	/* Two-phase deterministic condvar barrier:
	 * Phase 1: wait until all n workers enter hook barrier (R.in == n).
	 * Phase 2: main runs style-restore, then broadcasts R.go = 1 so
	 *          workers resume into post-restore hook tail and exit. */
	__atomic_store_n(&R.mode, 0, __ATOMIC_RELEASE);
	cmd_run("style-set {\"bg\":\"#1e2228\",\"blur\":8}", NULL, 0);
	pthread_mutex_lock(&R.lk);
	R.in = 0;
	R.go = 0;
	pthread_mutex_unlock(&R.lk);
	__atomic_store_n(&R.mode, mode, __ATOMIC_RELEASE);
	for (i = 0; i < n; i++)
		CHECK(!pthread_create(&th[i], NULL, race_worker, &j[i]));
	pthread_mutex_lock(&R.lk);
	while (R.in < n)
		pthread_cond_wait(&R.cv, &R.lk);
	pthread_mutex_unlock(&R.lk);
	cmd_run("style-restore", NULL, 0);
	pthread_mutex_lock(&R.lk);
	R.go = 1;
	pthread_cond_broadcast(&R.cv);
	pthread_mutex_unlock(&R.lk);
	for (i = 0; i < n; i++)
		CHECK(!pthread_join(th[i], NULL));
	__atomic_store_n(&R.mode, 0, __ATOMIC_RELEASE);
	CHECK(!mkd_style_installed());
	chk_restored(3u, H0, OP0);
	CHECK(!SUB(ms[2].root, "style"));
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
	CHECK(strstr(rep, exp) && mkd_style_installed() && T.n[7] == nk + 1u &&
	      T.rfl == 0x41u && T.n[8] == 1 && !T.n[9] && !T.n[10] &&
	      T.n[5] == nk && T.n[6] == nk && !SUB(ms[2].root, "style"));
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
		/* Exhaustive deterministic two-phase barrier matrix across
		 * hook entry (mode 1) and shadow callback (mode 2). */
		race_run(&env, 1, 2, 0, 0, 1, 1);
		CHECK(FN(&env, DrkFn, 7)(ms[0].sp, dr) == 7);
		race_run(&env, 1, 2, 0, 1, 1, 0);
		race_run(&env, 1, 1, 0, 0, 0, 0);
		race_run(&env, 1, 1, 1, 0, 0, 0);
		race_run(&env, 1, 1, 0, 1, 0, 0);
		race_run(&env, 1, 1, 1, 1, 0, 0);
		race_run(&env, 2, 1, 0, 2, 0, 0);
		race_run(&env, 2, 1, 1, 2, 0, 0);
		race_run(&env, 2, 2, 0, 0, 1, 1);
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
struct sp_fake_conn {
	unsigned char pad[0x268];
	int32_t pid;
};

struct sp_fake_win {
	unsigned char raw[0x120];
	CGRect bounds;
	unsigned post_moves;
};

struct sp_fake_tap {
	unsigned char pad[0x78];
	uint32_t cid;
};

struct sp_fake_ev {
	unsigned char pad[0x08];
	uint32_t type;
	uint32_t pad2;
	double xy[2];
};

static struct {
	struct sp_fake_conn c42, c99;
	struct sp_fake_win w[3];
	unsigned order_calls, last_order_cnt, freeze_calls, thaw_calls;
	unsigned tap_pass, send_pass;
	uint32_t last_wids[4];
	int last_ops[4];
} SP;

static void
sp_init_win(struct sp_fake_win *w, uint32_t wid, void *owner, CGRect b)
{
	int32_t lvl = 101;

	memset(w, 0, sizeof(*w));
	memcpy(w->raw + 0x00, &wid, sizeof(wid));
	memcpy(w->raw + 0x20, &lvl, sizeof(lvl));
	memcpy(w->raw + 0x30, &owner, sizeof(owner));
	w->bounds = b;
}

static void *
sp_win_by_id(uint32_t wid)
{
	int i;

	for (i = 0; i < 3; i++) {
		uint32_t id = 0;

		memcpy(&id, SP.w[i].raw, sizeof(id));
		if (id == wid)
			return &SP.w[i];
	}
	return NULL;
}

static void *
sp_conn_by_id(uint32_t cid)
{
	if (cid == 42u)
		return &SP.c42;
	if (cid == 99u)
		return &SP.c99;
	return NULL;
}

static CGRect
sp_win_bounds(void *win)
{
	return ((struct sp_fake_win *)win)->bounds;
}

static int
sp_order_cont(void *conn, const uint32_t *wids, const int *ops,
              const uint32_t *rel_wids, uint32_t count, int space_switch)
{
	uint32_t i;

	(void)conn;
	(void)rel_wids;
	(void)space_switch;
	SP.order_calls++;
	SP.last_order_cnt = count;
	for (i = 0; i < count && i < 4; i++) {
		SP.last_wids[i] = wids[i];
		SP.last_ops[i] = ops[i];
	}
	return 0;
}

static int
sp_shape_cont(void *win, void *r1, void *r2, int flags)
{
	(void)win;
	(void)r1;
	(void)r2;
	(void)flags;
	return 0;
}

static int
sp_move_cont(void *conn, const uint32_t *wids, uint32_t count, void *extra,
             float dx, float dy)
{
	uint32_t i;

	(void)conn;
	(void)extra;
	for (i = 0; i < count; i++) {
		struct sp_fake_win *w = sp_win_by_id(wids[i]);

		if (w) {
			w->bounds.origin.x += dx;
			w->bounds.origin.y += dy;
		}
	}
	return 0;
}

static void
sp_post_move(void *win)
{
	if (win)
		((struct sp_fake_win *)win)->post_moves++;
}

static void
sp_freeze(void *win)
{
	(void)win;
	SP.freeze_calls++;
}

static void
sp_thaw(void *win, int flag)
{
	(void)win;
	(void)flag;
	SP.thaw_calls++;
}

static void
sp_tap_cont(void *tap, void *ev)
{
	(void)tap;
	(void)ev;
	SP.tap_pass++;
}

static void
sp_send_cont(void *ev, void *conn)
{
	(void)ev;
	(void)conn;
	SP.send_pass++;
}

static void
run_server_popup_fsm_tests(void)
{
	struct mkd_ws_popup_anchor shm;
	struct mkd_server_popup_test_env env;
	struct sp_fake_tap tap42, tap99;
	struct sp_fake_ev ev;
	uint32_t wids[2], rel[2] = { 0, 0 }, rwid = 0;
	int ops[2], vis = 0, held = 0;
	uint64_t rseq = 0, roseq = 0;

	memset(&SP, 0, sizeof(SP));
	memset(&shm, 0, sizeof(shm));
	memset(&env, 0, sizeof(env));
	memset(&tap42, 0, sizeof(tap42));
	memset(&tap99, 0, sizeof(tap99));
	SP.c42.pid = 42;
	SP.c99.pid = 99;
	tap42.cid = 42u;
	tap99.cid = 99u;
	sp_init_win(&SP.w[0], 100u, &SP.c42, CGRectMake(10, 50, 180, 200));
	sp_init_win(&SP.w[1], 200u, &SP.c42, CGRectMake(20, 50, 180, 200));
	sp_init_win(&SP.w[2], 300u, &SP.c42, CGRectMake(30, 50, 180, 200));

	env.shm = &shm;
	env.order_cont = (void *)sp_order_cont;
	env.shape_cont = (void *)sp_shape_cont;
	env.move_cont = (void *)sp_move_cont;
	env.tap_cont = (void *)sp_tap_cont;
	env.send_cont = (void *)sp_send_cont;
	env.win_by_id = (void *)sp_win_by_id;
	env.conn_by_id = (void *)sp_conn_by_id;
	env.win_bounds = (void *)sp_win_bounds;
	env.post_move = (void *)sp_post_move;
	env.freeze = (void *)sp_freeze;
	env.thaw = (void *)sp_thaw;
	mkd_server_popup_test_bind(&env);

	/* T12: pre-order-out move/shape on W_A stealing a->seq must not
	 * block replacement W_B, and order-in calls post_move_now once. */
	mkd_ws_popup_anchor_arm(&shm, 42, 1, 100.0, 24.0, 0.0, 0.0, 0.0,
	                        1440.0, 900.0, 0.0, 0.0, 1440.0, 24.0, 0,
	                        60000000000ULL, 200000000ULL);
	wids[0] = 100u;
	ops[0] = 1;
	mkd_server_popup_test_order(&SP.c42, wids, ops, rel, 1);
	mkd_server_popup_test_state(&rwid, &rseq, &roseq, &vis, &held);
	CHECK(rwid == 100u && roseq == shm.seq && vis == 1 &&
	      NEAR(SP.w[0].bounds.origin.x, 100.0) && SP.w[0].post_moves == 1);

	/* Switch anchor to slot_x=260; W_A moves/shapes before order-out. */
	mkd_ws_popup_anchor_arm(&shm, 42, 1, 260.0, 24.0, 0.0, 0.0, 0.0,
	                        1440.0, 900.0, 0.0, 0.0, 1440.0, 24.0, 1,
	                        60000000000ULL, 200000000ULL);
	mkd_server_popup_test_move(&SP.c42, wids, 1, 0.0f, 0.0f);
	mkd_server_popup_test_shape(&SP.w[0], NULL, NULL, 0);
	mkd_server_popup_test_state(&rwid, &rseq, &roseq, &vis, &held);
	CHECK(rwid == 100u && rseq == shm.seq && roseq == 0);

	/* Replacement W_B (200) orders in and takes over anchor cleanly. */
	wids[0] = 200u;
	ops[0] = 1;
	mkd_server_popup_test_order(&SP.c42, wids, ops, rel, 1);
	mkd_server_popup_test_state(&rwid, &rseq, &roseq, &vis, &held);
	CHECK(rwid == 200u && roseq == shm.seq &&
	      NEAR(SP.w[1].bounds.origin.x, 260.0) && SP.w[1].post_moves == 1);

	/* Submenu W_C (300) at same ordered seq is NOT hijacked to panel. */
	wids[0] = 300u;
	ops[0] = 1;
	mkd_server_popup_test_order(&SP.c42, wids, ops, rel, 1);
	mkd_server_popup_test_state(&rwid, &rseq, &roseq, &vis, &held);
	CHECK(rwid == 200u && NEAR(SP.w[2].bounds.origin.x, 30.0));

	/* T13: same-batch [100:out, 200:in] bypasses 200ms sw_hold. */
	sp_init_win(&SP.w[0], 100u, &SP.c42, CGRectMake(10, 50, 180, 200));
	sp_init_win(&SP.w[1], 200u, &SP.c42, CGRectMake(20, 50, 180, 200));
	mkd_server_popup_test_bind(&env);
	SP.freeze_calls = SP.thaw_calls = SP.order_calls = 0;
	mkd_ws_popup_anchor_arm(&shm, 42, 1, 100.0, 24.0, 0.0, 0.0, 0.0,
	                        1440.0, 900.0, 0.0, 0.0, 1440.0, 24.0, 0,
	                        60000000000ULL, 200000000ULL);
	wids[0] = 100u;
	ops[0] = 1;
	mkd_server_popup_test_order(&SP.c42, wids, ops, rel, 1);
	mkd_ws_popup_anchor_arm(&shm, 42, 1, 320.0, 24.0, 0.0, 0.0, 0.0,
	                        1440.0, 900.0, 0.0, 0.0, 1440.0, 24.0, 1,
	                        60000000000ULL, 200000000ULL);
	wids[0] = 100u;
	ops[0] = 0;
	wids[1] = 200u;
	ops[1] = 1;
	mkd_server_popup_test_order(&SP.c42, wids, ops, rel, 2);
	mkd_server_popup_test_state(&rwid, &rseq, &roseq, &vis, &held);
	CHECK(SP.freeze_calls == 0 && held == 0 && SP.last_order_cnt == 2 &&
	      SP.last_wids[0] == 100u && SP.last_ops[0] == 0 &&
	      SP.last_wids[1] == 200u && SP.last_ops[1] == 1 && rwid == 200u &&
	      NEAR(SP.w[1].bounds.origin.x, 320.0));

	/* Solo order-out holds, and hold_flush_all(1) clears root & vis. */
	wids[0] = 200u;
	ops[0] = 0;
	mkd_server_popup_test_order(&SP.c42, wids, ops, rel, 1);
	mkd_server_popup_test_state(&rwid, &rseq, &roseq, &vis, &held);
	CHECK(SP.freeze_calls == 1 && held == 1);
	mkd_server_popup_test_flush(1);
	mkd_server_popup_test_state(&rwid, &rseq, &roseq, &vis, &held);
	CHECK(rwid == 0 && vis == 0 && held == 0 && SP.thaw_calls == 1);

	/* T14: switch-gap hover_filter_armed suppresses panel-rect hover
	 * even when vis_box.valid == 0 while anchor_shm is armed. */
	SP.tap_pass = SP.send_pass = 0;
	memset(&ev, 0, sizeof(ev));
	ev.type = 5u;
	ev.xy[0] = 120.0;
	ev.xy[1] = 12.0;
	mkd_server_popup_test_send(&ev, &SP.c42);
	mkd_server_popup_test_tap(&tap42, &ev);
	CHECK(SP.send_pass == 0 && SP.tap_pass == 0);

	/* Outside panel rect passes through. */
	ev.xy[1] = 200.0;
	mkd_server_popup_test_send(&ev, &SP.c42);
	mkd_server_popup_test_tap(&tap42, &ev);
	CHECK(SP.send_pass == 1 && SP.tap_pass == 1);

	/* Different PID inside panel rect passes through. */
	ev.xy[1] = 12.0;
	mkd_server_popup_test_send(&ev, &SP.c99);
	mkd_server_popup_test_tap(&tap99, &ev);
	CHECK(SP.send_pass == 2 && SP.tap_pass == 2);

	/* Disarming anchor_shm allows panel-rect hover through again. */
	mkd_ws_popup_anchor_disarm(&shm);
	mkd_server_popup_test_send(&ev, &SP.c42);
	mkd_server_popup_test_tap(&tap42, &ev);
	CHECK(SP.send_pass == 3 && SP.tap_pass == 3);

	mkd_server_popup_test_bind(NULL);
}

int
main(int argc, char **argv)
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

	if (argc == 2 && !strcmp(argv[1], "--owner-zombie-child")) {
		char b;

		(void)read(0, &b, 1);
		_exit(0);
	}
	if (argc == 2 && !strcmp(argv[1], "--reveal-recipient"))
		return run_reveal_recipient();
	MKD_SUITE_DISPATCH_SERVE(argc, argv);
	(void)argc, (void)argv;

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
	run_menu_context_suite();
	run_server_popup_fsm_tests();
	puts("PASS: menu-bar style JSON, SkyLight QFA/Solarium contract, "
	     "condvar restore barriers, context release and reveal grid");
	MKD_RUN_CONTRACTS_SUITE(argc, argv);
	return 0;
}
