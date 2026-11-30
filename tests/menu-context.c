#include <ptrauth.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/menubar/menu-context.h"

#define CHECK(x)                                                        \
        do {                                                            \
                if (!(x)) {                                             \
                        fprintf(stderr, "%s:%d: failed %s\n", __FILE__, \
                                __LINE__, #x);                          \
                        exit(1);                                        \
                }                                                       \
        } while (0)

static unsigned char spaces[3][0x140];
static void *model;
static unsigned destroyed;

static void
walk(void (^visit)(void *))
{
	unsigned i;

	visit(NULL);
	for (i = 0; i < 3; i++)
		visit(spaces[i]);
}

static void
destroy(void *context)
{
	CHECK(context == model);
	destroyed++;
}

static int fake_queue;
static unsigned descheduled;
static unsigned ops_destroyed;
static void *ops_expected;
static void *desched_space;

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

static void
test_clear_ops(void)
{
	unsigned char sp[0x140];
	unsigned char expected[sizeof(sp)];
	void *vtable[2];
	void **ctx_mem;
	void *output = sp;
	void *fn_ptr;
	struct mak4_menu_context_ops ops = {
		&fake_queue,
		fake_debounce,
		fake_deschedule,
	};

	memset(sp, 0, sizeof(sp));
	ctx_mem = calloc(2, sizeof(void *));
	CHECK(ctx_mem);
	ops_expected = ctx_mem;
	fn_ptr = ptrauth_strip((void *)ops_destroy,
	                       ptrauth_key_function_pointer);
	vtable[0] = NULL;
	vtable[1] = ptrauth_sign_unauthenticated(
		fn_ptr, ptrauth_key_function_pointer,
		ptrauth_blend_discriminator(&vtable[1], 0xab42));
	ctx_mem[0] = ptrauth_sign_unauthenticated(
		(void *)vtable, ptrauth_key_process_independent_data,
		ptrauth_blend_discriminator(ctx_mem, 0x540a));
	memcpy(sp + 0xc8, &ctx_mem, sizeof(ctx_mem));

	memcpy(sp + 0x58, &output, sizeof(output));
	memcpy(expected, sp, sizeof(sp));
	CHECK(!mak4_menu_context_clear_ops(sp, &ops));
	CHECK(!memcmp(expected, sp, sizeof(sp)) && !ops_destroyed &&
	      !descheduled);

	memset(sp + 0x58, 0, sizeof(output));
	sp[0xb3] = 1;
	memcpy(expected, sp, sizeof(sp));
	CHECK(!mak4_menu_context_clear_ops(sp, &ops));
	CHECK(!memcmp(expected, sp, sizeof(sp)) && !ops_destroyed &&
	      !descheduled);

	sp[0xb3] = 0;
	sp[0xb7] = 1;
	desched_space = NULL;
	CHECK(mak4_menu_context_clear_ops(sp, &ops));
	CHECK(descheduled == 1 && desched_space == sp && sp[0xb7] == 0);
	CHECK(ops_destroyed == 1);
	memcpy(&ctx_mem, sp + 0xc8, sizeof(ctx_mem));
	CHECK(ctx_mem == NULL);
	CHECK(!mak4_menu_context_clear_ops(sp, &ops));
	CHECK(!mak4_menu_context_clear_ops(sp, NULL));
}

int
main(void)
{
	unsigned char expected[sizeof(spaces)];
	void *output = spaces;
	unsigned i;

	CHECK(mak4_menu_context_count(walk) == 0);
	model = malloc(120);
	CHECK(model);
	memcpy(spaces[0] + 0xc8, &model, sizeof(model));
	CHECK(mak4_menu_context_count(walk) == 1);
	memcpy(spaces[0] + 0x60, &output, sizeof(output));
	memcpy(expected, spaces, sizeof(spaces));
	CHECK(!mak4_menu_context_clear(spaces[0], destroy));
	CHECK(!memcmp(expected, spaces, sizeof(spaces)) && !destroyed);
	memset(spaces[0] + 0x60, 0, sizeof(output));
	spaces[0][0xb3] = 1;
	memcpy(expected, spaces, sizeof(spaces));
	CHECK(!mak4_menu_context_clear(spaces[0], destroy));
	CHECK(!memcmp(expected, spaces, sizeof(spaces)) && !destroyed);
	spaces[0][0xb3] = 0;
	CHECK(!mak4_menu_context_clear(spaces[0], NULL));
	CHECK(!mak4_menu_context_clear(NULL, destroy));
	for (i = 0; i < 3; i++) {
		if (i) {
			model = malloc(120);
			CHECK(model);
			memcpy(spaces[0] + 0xc8, &model, sizeof(model));
		}
		memcpy(expected, spaces, sizeof(spaces));
		memset(expected + 0xc8, 0, sizeof(model));
		CHECK(mak4_menu_context_clear(spaces[0], destroy));
		CHECK(!memcmp(expected, spaces, sizeof(spaces)));
		CHECK(destroyed == i + 1);
		CHECK(!mak4_menu_context_count(walk));
		CHECK(!mak4_menu_context_clear(spaces[0], destroy));
	}
	test_clear_ops();
	puts("PASS: context release skips outputs and busy Spaces; "
	     "replacement and repeated release change only "
	     "the context pointer");
	return 0;
}
