#include <CoreGraphics/CGGeometry.h>
#include <ptrauth.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/menubar/server-sky.h"

struct TestResume {
	const CGRect *rect;
	uintptr_t epilogue;
};
extern struct TestResume s_cp(void *sp, void *out_t, double reveal);
extern int s_va(uint8_t *sp);
extern void mak4_sky_rhead_clear(void);
extern void mak4_sky_rhead_prune(void *const *live, size_t cnt);
extern int mak4_sky_rhead_get(void *sp, double *amt);
extern size_t mak4_sky_rhead_len(void);
extern void mak4_sky_test_bind(double (*h)(void *), CGRect (*b)(void *),
                               float (*o)(void *), int (*s)(void *),
                               void (*w)(void *, void (^)(void *, void *)),
                               void **vs, void **cs);
extern unsigned long mak4_sky_rpost(void);

#define CHECK(x)                                                        \
        do {                                                            \
                if (!(x)) {                                             \
                        fprintf(stderr, "%s:%d: failed %s\n", __FILE__, \
                                __LINE__, #x);                          \
                        exit(1);                                        \
                }                                                       \
        } while (0)

static unsigned char spaces[3][0x140];
static unsigned char sess0[0x30], sess1[0xe8], sess2[0x250], sess3[0xf0];
static void *vsess_root;
static int fake_queue, fake_stat;
static unsigned descheduled, ops_destroyed;
static void *ops_expected, *desched_space;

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
check_reveal_and_rhead(void)
{
	void *p1 = sess1, *p2 = sess2, *p3 = sess3, *live[1];
	double amt = -1.0;
	unsigned long p0;

	memset(sess0, 0, sizeof(sess0));
	memset(sess1, 0, sizeof(sess1));
	memset(sess2, 0, sizeof(sess2));
	memset(sess3, 0, sizeof(sess3));
	memcpy(sess0 + 0x20, &p1, sizeof(p1));
	memcpy(sess1 + 0xd8, &p2, sizeof(p2));
	memcpy(sess2 + 0x240, &p3, sizeof(p3));
	vsess_root = sess0;

	mak4_sky_rhead_clear();
	mak4_sky_test_bind(fake_h, fake_b, fake_o, fake_s, fake_w, &vsess_root,
	                   NULL);

	/* c_s == 0: unclamped reveal stored in rhead, deduplicated on repeat.
	 */
	fake_stat = 0;
	set_reveal_lim(0.25);
	set_space_reveal(spaces[0], 0.75);
	s_cp(spaces[0], NULL, 0.0);
	p0 = mak4_sky_rpost();
	CHECK(p0 == 1 && mak4_sky_rhead_len() == 1);
	CHECK(mak4_sky_rhead_get(spaces[0], &amt) && amt == 0.75);
	CHECK(s_va(spaces[0]) == 1);
	s_cp(spaces[0], NULL, 0.0);
	CHECK(mak4_sky_rpost() == p0);

	/* c_s == 1: clamped to min(sp + 0x80, lim). */
	fake_stat = 1;
	set_reveal_lim(0.40);
	set_space_reveal(spaces[0], 0.90);
	s_cp(spaces[0], NULL, 0.0);
	CHECK(mak4_sky_rpost() == p0 + 1);
	CHECK(mak4_sky_rhead_get(spaces[0], &amt) && amt == 0.40);
	CHECK(s_va(spaces[0]) == 1);

	/* Raw increases above lim: clamped value unchanged, no duplicate post.
	 */
	p0 = mak4_sky_rpost();
	set_space_reveal(spaces[0], 1.00);
	s_cp(spaces[0], NULL, 0.0);
	CHECK(mak4_sky_rpost() == p0);
	CHECK(mak4_sky_rhead_get(spaces[0], &amt) && amt == 0.40);

	/* lim drops to 0.0: clamped to 0.0 and s_va reports hidden. */
	set_reveal_lim(0.0);
	s_cp(spaces[0], NULL, 0.0);
	CHECK(mak4_sky_rpost() == p0 + 1);
	CHECK(mak4_sky_rhead_get(spaces[0], &amt) && amt == 0.0);
	CHECK(s_va(spaces[0]) == 0);

	/* NULL session chain when c_s == 1 clamps cleanly to 0.0. */
	vsess_root = NULL;
	set_space_reveal(spaces[1], 0.80);
	s_cp(spaces[1], NULL, 0.0);
	CHECK(mak4_sky_rhead_get(spaces[1], &amt) && amt == 0.0);
	CHECK(s_va(spaces[1]) == 0);

	/* Populate 3 spaces, prune dead pointers, preserve surviving space. */
	vsess_root = sess0;
	fake_stat = 0;
	set_space_reveal(spaces[1], 0.50);
	set_space_reveal(spaces[2], 1.00);
	s_cp(spaces[1], NULL, 0.0);
	s_cp(spaces[2], NULL, 0.0);
	CHECK(mak4_sky_rhead_len() == 3);
	live[0] = spaces[1];
	mak4_sky_rhead_prune(live, 1);
	CHECK(mak4_sky_rhead_len() == 1);
	CHECK(!mak4_sky_rhead_get(spaces[0], NULL));
	CHECK(mak4_sky_rhead_get(spaces[1], &amt) && amt == 0.50);
	CHECK(!mak4_sky_rhead_get(spaces[2], NULL));

	/* Reload clear empties rhead so next s_cp posts again for same amount.
	 */
	p0 = mak4_sky_rpost();
	mak4_sky_rhead_clear();
	CHECK(mak4_sky_rhead_len() == 0);
	CHECK(!mak4_sky_rhead_get(spaces[1], NULL));
	s_cp(spaces[1], NULL, 0.0);
	CHECK(mak4_sky_rpost() == p0 + 1);
	CHECK(mak4_sky_rhead_len() == 1);
	CHECK(mak4_sky_rhead_get(spaces[1], &amt) && amt == 0.50);
	mak4_sky_rhead_clear();
}

static void
walk(void (^visit)(void *))
{
	unsigned i;

	visit(NULL);
	for (i = 0; i < 3; i++)
		visit(spaces[i]);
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

int
main(void)
{
	unsigned char expected[sizeof(spaces[0])];
	void *vtable[2], **ctx_mem, *output = spaces;
	struct mak4_menu_context_ops ops = {
		&fake_queue,
		fake_debounce,
		fake_deschedule,
	};
	unsigned i;

	CHECK(mak4_menu_context_count(walk) == 0);
	ctx_mem = make_ctx(vtable);
	ops_expected = ctx_mem;
	memcpy(spaces[0] + 0xc8, &ctx_mem, sizeof(ctx_mem));
	CHECK(mak4_menu_context_count(walk) == 1);

	memcpy(spaces[0] + 0x58, &output, sizeof(output));
	memcpy(expected, spaces[0], sizeof(expected));
	CHECK(!mak4_menu_context_clear_ops(spaces[0], &ops));
	CHECK(!memcmp(expected, spaces[0], sizeof(expected)) &&
	      !ops_destroyed && !descheduled);

	memset(spaces[0] + 0x58, 0, sizeof(output));
	spaces[0][0xb3] = 1;
	memcpy(expected, spaces[0], sizeof(expected));
	CHECK(!mak4_menu_context_clear_ops(spaces[0], &ops));
	CHECK(!memcmp(expected, spaces[0], sizeof(expected)) &&
	      !ops_destroyed && !descheduled);

	spaces[0][0xb3] = 0;
	CHECK(!mak4_menu_context_clear_ops(spaces[0], NULL));
	CHECK(!mak4_menu_context_clear_ops(NULL, &ops));

	for (i = 0; i < 3; i++) {
		if (i) {
			ctx_mem = make_ctx(vtable);
			ops_expected = ctx_mem;
			memcpy(spaces[0] + 0xc8, &ctx_mem, sizeof(ctx_mem));
		}
		spaces[0][0xb7] = 1;
		desched_space = NULL;
		CHECK(mak4_menu_context_clear_ops(spaces[0], &ops));
		CHECK(descheduled == i + 1 && desched_space == spaces[0] &&
		      spaces[0][0xb7] == 0);
		CHECK(ops_destroyed == i + 1);
		CHECK(!mak4_menu_context_count(walk));
		CHECK(!mak4_menu_context_clear_ops(spaces[0], &ops));
	}
	check_reveal_and_rhead();
	puts("PASS: context release skips outputs and busy Spaces; "
	     "reveal clamp, rhead pruning and reload clear verified");
	return 0;
}
