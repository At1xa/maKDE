#include <CoreGraphics/CGGeometry.h>
#include <ptrauth.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/menubar/server-sky.h"

#define CHECK(x)                                                        \
        do {                                                            \
                if (!(x)) {                                             \
                        fprintf(stderr, "%s:%d: failed %s\n", __FILE__, \
                                __LINE__, #x);                          \
                        exit(1);                                        \
                }                                                       \
        } while (0)

static unsigned char spaces[3][0x140];
static int fake_queue;
static unsigned descheduled, ops_destroyed;
static void *ops_expected, *desched_space;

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
	puts("PASS: context release skips outputs and busy Spaces; "
	     "replacement and repeated release change only "
	     "the context pointer");
	return 0;
}
