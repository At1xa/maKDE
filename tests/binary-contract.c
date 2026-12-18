/*
 * Consolidated binary contract tests: executable code-page patching &
 * continuations, Mach-O image UUID & ARM64 matchers, and notification-owner
 * Mach-O scanning & cache invalidation.
 *
 * Build:
 *   $(C99S) tests/binary-contract.c build/code-page.o build/image-uuid.o \
 *       build/notification-owner.o build/notification-padding.o \
 *       -framework CoreFoundation -lobjc -o build/binary-contract-test
 */
#include "helpers.h"
#include <CoreFoundation/CoreFoundation.h>
#include <dlfcn.h>
#include <libkern/OSByteOrder.h>
#include <libkern/OSCacheControl.h>
#include <mach-o/dyld.h>
#include <mach-o/fat.h>
#include <mach-o/loader.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/mman.h>
#include <sys/time.h>

#include "../src/menubar/arm64-match.h"
#include "../src/menubar/code-page.h"
#include "../src/menubar/image-uuid.h"
#include "../src/menubar/notification-owner.h"
#include "../src/menubar/notification-padding.h"

/* Satisfy tests/notification-padding.S external selector symbols. */
SEL mkd_test_thickness_selector, mkd_test_revealed_selector;
extern const uint32_t mkd_test_padding_sequence[];

/* --- Part 1: code-page.c --- */

static void
assert_rx_page(void *page)
{
	vm_region_basic_info_data_64_t info;
	mach_msg_type_number_t count = VM_REGION_BASIC_INFO_COUNT_64;
	mach_vm_address_t address = (mach_vm_address_t)page;
	mach_vm_size_t size;
	mach_port_t object;

	CHECK(mach_vm_region(mach_task_self(), &address, &size,
	                     VM_REGION_BASIC_INFO_64, (vm_region_info_t)&info,
	                     &count, &object) == KERN_SUCCESS);
	CHECK(info.protection == (VM_PROT_READ | VM_PROT_EXECUTE));
	if (MACH_PORT_VALID(object))
		mach_port_deallocate(mach_task_self(), object);
}

static int
cont_target_add(int x)
{
	return x + 100;
}

static void
test_code_page(void)
{
	/* mov w0, #42; ret */
	const uint32_t original[] = { 0x52800540u, 0xd65f03c0u };
	/* mov w0, #7 */
	const uint32_t replacement = 0x528000e0u;
	/* Four valid prologue/arithmetic ops: add w0, w0, #1 x4 */
	const uint32_t four_adds[4] = { 0x11000400u, 0x11000400u, 0x11000400u,
	                                0x11000400u };
	const uint32_t nops[4] = { 0xd503201fu, 0xd503201fu, 0xd503201fu,
	                           0xd503201fu };
	unsigned char *page, *expected;
	uint32_t *entry, *words, jw[4], bad_j[4];
	int (*call0)(void);
	int (*call1)(int);
	void *cont = NULL, *nullp = NULL;
	uintptr_t stripped;
	size_t page_words = vm_page_size / sizeof(uint32_t), off;
	int code = 123;

	/* Jump-word generation & detection. */
	mkd_code_jump_words(jw, (const void *)cont_target_add);
	CHECK(mkd_code_is_jump(jw));
	CHECK(!mkd_code_is_jump(NULL));
	CHECK(!mkd_code_is_jump(original));
	memcpy(bad_j, jw, sizeof(jw));
	bad_j[0] ^= 1u;
	CHECK(!mkd_code_is_jump(bad_j));
	memcpy(bad_j, jw, sizeof(jw));
	bad_j[1] ^= 1u;
	CHECK(!mkd_code_is_jump(bad_j));
	stripped = (uintptr_t)ptrauth_strip((void *)cont_target_add,
	                                    ptrauth_key_function_pointer);
	CHECK(!memcmp(jw + 2, &stripped, sizeof(stripped)));

	/* Continuation page execution, protection, err helper and free. */
	CHECK(mkd_code_page_continuation(four_adds, stripped, &cont) == 0);
	CHECK(cont != NULL);
	assert_rx_page(cont);
	CHECK(!memcmp(cont, four_adds, sizeof(four_adds)));
	CHECK(mkd_code_is_jump((const uint32_t *)cont + 4));
	CHECK(!memcmp((const uint32_t *)cont + 6, &stripped,
	              sizeof(stripped)));
	call1 = ptrauth_sign_unauthenticated(cont,
	                                     ptrauth_key_function_pointer, 0);
	CHECK(call1(5) == 109);
	mkd_code_page_free(&cont);
	CHECK(cont == NULL);
	mkd_code_page_free(&nullp);
	mkd_code_page_free(NULL);

	CHECK(!mkd_code_continuation_err(four_adds, stripped, &cont, "test"));
	CHECK(cont != NULL);
	call1 = ptrauth_sign_unauthenticated(cont,
	                                     ptrauth_key_function_pointer, 0);
	CHECK(call1(10) == 114);
	mkd_code_page_free(&cont);
	CHECK(cont == NULL);

	/* Executable page patch, restore and bounds. */
	page = mmap(NULL, vm_page_size, PROT_READ | PROT_WRITE,
	            MAP_PRIVATE | MAP_ANON, -1, 0);
	CHECK(page != MAP_FAILED);
	expected = malloc(vm_page_size);
	CHECK(expected != NULL);
	memset(page, 0xa5, vm_page_size);
	entry = (uint32_t *)(page + 0x40);
	memcpy(entry, original, sizeof(original));
	memcpy(expected, page, vm_page_size);
	sys_icache_invalidate(page, vm_page_size);
	CHECK(!mprotect(page, vm_page_size, PROT_READ | PROT_EXEC));
	call0 = ptrauth_sign_unauthenticated((void *)entry,
	                                     ptrauth_key_function_pointer, 0);
	CHECK(call0() == 42);

	CHECK(!mkd_code_page_patch(entry, &replacement, 1, &code));
	CHECK(!code && call0() == 7);
	memcpy(expected + 0x40, &replacement, sizeof(replacement));
	CHECK(!memcmp(page, expected, vm_page_size));
	assert_rx_page(page);

	/* Idempotent re-patch, cross-page, overflow, unaligned, NULL. */
	CHECK(!mkd_code_page_patch(entry, &replacement, 1, &code));
	CHECK(mkd_code_page_patch((uint32_t *)(page + vm_page_size - 4),
	                          original, 2, &code) != NULL);
	CHECK(mkd_code_page_patch(entry, original, SIZE_MAX, &code) != NULL);
	for (off = 1; off < 4; off++)
		CHECK(mkd_code_page_patch((uint32_t *)(page + off), original,
		                          1, &code) != NULL);
	CHECK(!memcmp(page, expected, vm_page_size) && !code);
	CHECK(!mkd_code_page_patch(NULL, NULL, 0, &code));
	CHECK(mkd_code_page_patch(NULL, original, 1, &code) != NULL);
	CHECK(mkd_code_page_patch(entry, NULL, 1, &code) != NULL);

	/* Restore original function. */
	CHECK(!mkd_code_page_patch(entry, original, 2, &code));
	CHECK(call0() == 42);
	memcpy(expected + 0x40, original, sizeof(original));
	CHECK(!memcmp(page, expected, vm_page_size));
	assert_rx_page(page);

	/* Word-offset boundary sweep across [0..page_words - 1]. */
	words = (uint32_t *)page;
	{
		size_t probes[6];
		size_t pi;

		probes[0] = 0;
		probes[1] = 1;
		probes[2] = page_words / 2;
		probes[3] = page_words - 4;
		probes[4] = page_words - 2;
		probes[5] = page_words - 1;
		for (pi = 0; pi < TEST_LEN(probes); pi++) {
			size_t woff = probes[pi];
			size_t rem = page_words - woff;
			size_t fit = rem < 4 ? rem : 4;

			CHECK(!mkd_code_page_patch(words + woff, nops, fit,
			                           &code));
			CHECK(!memcmp(words + woff, nops,
			              fit * sizeof(uint32_t)));
			assert_rx_page(page);
			CHECK(!mkd_code_page_patch(words + woff, nops, 0,
			                           &code));
			/* Crossing the page boundary always fails. */
			CHECK(mkd_code_page_patch(words + woff, nops, rem + 1,
			                          &code) != NULL);
		}
		/* count == 0 at page_words is a no-op before deref. */
		CHECK(!mkd_code_page_patch(words + page_words, nops, 0,
		                           &code));
	}

	CHECK(!munmap(page, vm_page_size));
	free(expected);
}

/* --- Part 2: image-uuid.c + arm64-match.h --- */

static uint32_t
enc_adrp(unsigned rd, int64_t pages)
{
	uint32_t imm = (uint32_t)pages & 0x1fffffu;
	uint32_t immlo = imm & 0x3u;
	uint32_t immhi = (imm >> 2) & 0x7ffffu;

	return 0x90000000u | (immlo << 29) | (immhi << 5) | (rd & 0x1fu);
}

static uint32_t
enc_add_imm(unsigned rd, unsigned rn, unsigned imm12, unsigned shift)
{
	return 0x91000000u | ((shift & 1u) << 22) | ((imm12 & 0xfffu) << 10) |
	       ((rn & 0x1fu) << 5) | (rd & 0x1fu);
}

static uint32_t
enc_ldr64(unsigned rt, unsigned rn, unsigned imm12)
{
	return 0xf9400000u | ((imm12 & 0xfffu) << 10) | ((rn & 0x1fu) << 5) |
	       (rt & 0x1fu);
}

static uint32_t
enc_str64(unsigned rt, unsigned rn, unsigned imm12)
{
	return 0xf9000000u | ((imm12 & 0xfffu) << 10) | ((rn & 0x1fu) << 5) |
	       (rt & 0x1fu);
}

static void
test_arm64_matchers(void)
{
	static const unsigned widths[] = { 1, 2, 8, 12, 19, 21, 26, 32, 48 };
	static const int64_t disps[] = { 0,       1,        -1,
	                                 17,      -17,      0x1234,
	                                 -0x1234, 33554431, -33554432 };
	static const int64_t pg_offs[] = { 0,        1,       -1,
	                                   3,        -4,      0x12345,
	                                   -0x12345, 0xfffff, -0x100000 };
	size_t i;
	uint32_t pair[2];
	unsigned rd, rt;

	/* mkd_arm64_sext */
	for (i = 0; i < TEST_LEN(widths); i++) {
		unsigned b = widths[i];
		uint64_t half = 1ULL << (b - 1);
		uint64_t mask = (b == 64) ? ~0ULL : ((1ULL << b) - 1ULL);

		CHECK(mkd_arm64_sext(0, b) == 0);
		CHECK(mkd_arm64_sext(mask, b) == -1);
		CHECK(mkd_arm64_sext(half, b) == -(int64_t)half);
		if (b > 1) {
			CHECK(mkd_arm64_sext(1, b) == 1);
			CHECK(mkd_arm64_sext(half - 1, b) ==
			      (int64_t)(half - 1));
		}
	}

	/* mkd_arm64_branch_target & mkd_arm64_bl */
	for (i = 0; i < TEST_LEN(disps); i++) {
		uint32_t imm = (uint32_t)disps[i] & 0x03ffffffu;
		uint32_t b_word = 0x14000000u | imm;
		uint32_t bl_word = 0x94000000u | imm;

		CHECK(mkd_arm64_branch_target(&b_word) == &b_word + disps[i]);
		CHECK(mkd_arm64_branch_target(&bl_word) ==
		      &bl_word + disps[i]);
		CHECK(mkd_arm64_bl(&bl_word) == &bl_word + disps[i]);
		CHECK(mkd_arm64_bl(&b_word) == NULL);
	}
	{
		uint32_t nop = 0xd503201fu;
		uint32_t cbz = 0xb4000040u;

		CHECK(mkd_arm64_branch_target(&nop) == NULL);
		CHECK(mkd_arm64_branch_target(&cbz) == NULL);
		CHECK(mkd_arm64_bl(&nop) == NULL);
	}

	/* mkd_arm64_adrp / adrp_add / adrp_ldr64 / adrp_str64 */
	for (i = 0; i < TEST_LEN(pg_offs); i++) {
		uintptr_t base = (uintptr_t)pair & ~(uintptr_t)0xfffu;
		uintptr_t want_pg =
			base + (uintptr_t)((uint64_t)pg_offs[i] << 12);

		rd = (unsigned)(i * 3u) & 31u;
		pair[0] = enc_adrp(rd, pg_offs[i]);
		{
			unsigned got_rd = 99;

			CHECK(mkd_arm64_adrp(pair, &got_rd) == want_pg &&
			      got_rd == rd);
			CHECK(mkd_arm64_adrp(pair, NULL) == want_pg);
		}
		/* adrp + add (shift=0 and shift=1) */
		pair[1] = enc_add_imm(0, rd, 0x345u, 0);
		CHECK(mkd_arm64_adrp_add(pair) == want_pg + 0x345u);
		pair[1] = enc_add_imm(1, rd, 0x12u, 1);
		CHECK(mkd_arm64_adrp_add(pair) ==
		      want_pg + ((uintptr_t)0x12u << 12));
		pair[1] = enc_add_imm(0, (rd + 1u) & 31u, 0x345u, 0);
		CHECK(mkd_arm64_adrp_add(pair) == 0);
		pair[1] = 0xd503201fu;
		CHECK(mkd_arm64_adrp_add(pair) == 0);

		/* adrp + ldr64 */
		pair[1] = enc_ldr64(5, rd, 0x102u);
		CHECK(mkd_arm64_adrp_ldr64(pair) == want_pg + 0x102u * 8u);
		pair[1] = enc_ldr64(5, (rd + 1u) & 31u, 0x102u);
		CHECK(mkd_arm64_adrp_ldr64(pair) == 0);
		pair[1] = enc_str64(5, rd, 0x102u);
		CHECK(mkd_arm64_adrp_ldr64(pair) == 0);

		/* adrp + str64 */
		rt = 99;
		pair[1] = enc_str64((unsigned)(i & 31u), rd, 0x8bu);
		CHECK(mkd_arm64_adrp_str64(pair, &rt) ==
		              want_pg + 0x8bu * 8u &&
		      rt == (unsigned)(i & 31u));
		CHECK(mkd_arm64_adrp_str64(pair, NULL) ==
		      want_pg + 0x8bu * 8u);
		pair[1] = enc_str64(0, (rd + 1u) & 31u, 0x8bu);
		CHECK(mkd_arm64_adrp_str64(pair, &rt) == 0);
		pair[1] = enc_ldr64(0, rd, 0x8bu);
		CHECK(mkd_arm64_adrp_str64(pair, &rt) == 0);
	}
	/* Non-adrp first word rejected by all adrp_* helpers. */
	pair[0] = 0x10000008u; /* adr x8, #0 */
	pair[1] = enc_add_imm(8, 8, 4, 0);
	CHECK(!mkd_arm64_adrp(pair, NULL) && !mkd_arm64_adrp_add(pair) &&
	      !mkd_arm64_adrp_ldr64(pair) &&
	      !mkd_arm64_adrp_str64(pair, NULL));

	/* mkd_arm64_prologue_ok */
	{
		static const uint32_t good[] = {
			0xd503237fu, /* pacibsp */
			0xd503233fu, /* paciasp */
			0xd503201fu, /* nop */
			0xd503245fu, /* bti c */
			0xd104c3ffu, /* sub sp, sp, #0x130 */
			0x910043ffu, /* add sp, sp, #0x10 */
			0x9100c3fdu, /* add x29, sp, #0x30 */
			0xa9027bfdu, /* stp x29, x30, [sp, #0x20] */
			0x6d0c2bebu, /* stp d11, d10, [sp, #0x60] */
			0xad0003e0u, /* stp q0, q0, [sp] */
			0xf90003e0u, /* str x0, [sp] */
			0xf81f0fe0u, /* str x0, [sp, #-16]! */
			0xfd0003e0u, /* str d0, [sp] */
			0xb90003e0u, /* str w0, [sp] */
			0xaa0003f4u, /* mov x20, x0 */
			0x2a0103e8u, /* mov w8, w1 */
			0x52800020u, /* mov w0, #1 */
			0x12800000u, /* movn w0, #0 */
		};
		static const uint32_t bad[] = {
			0x90000008u, /* adrp */
			0x94000001u, /* bl */
			0x14000001u, /* b */
			0xb4000040u, /* cbz */
			0x36000040u, /* tbz */
			0x58000050u, /* ldr x16, literal */
		};

		CHECK(mkd_arm64_prologue_ok(good, TEST_LEN(good)));
		CHECK(!mkd_arm64_prologue_ok(good, 0));
		CHECK(!mkd_arm64_prologue_ok(NULL, 1));
		for (i = 0; i < TEST_LEN(bad); i++)
			CHECK(!mkd_arm64_prologue_ok(&bad[i], 1));
	}

	/* mkd_arm64_find_unique & mkd_arm64_find_batch (>64 patterns,
	 * masked-first anchor, all-masked fallback, duplicate rejection). */
	{
		uint32_t code[160];
		uint32_t w_dup[2] = { 0xaa0103e0u, 0xaa0203e1u };
		uint32_t w_miss[2] = { 0xdeadbeefu, 0xcafebabeu };
		uint32_t w_mid[3] = { 0x94000000u, 0x528000a0u, 0x90000001u };
		uint32_t m_mid[3] = { MKD_A64_BRANCH, MKD_A64_EXACT,
		                      MKD_A64_ADRP };
		uint32_t w_allm[2] = { 0x94000000u, 0xb4000002u };
		uint32_t m_allm[2] = { MKD_A64_BRANCH, MKD_A64_CBZ };
		uint32_t w_one[70];
		struct mkd_arm64_pat pats[74];
		const uint32_t *out[74];

		for (i = 0; i < TEST_LEN(code); i++)
			code[i] = 0xd503201fu;
		/* Unique 1-word patterns at indices 0..69 (spans >64 chunk).
		 */
		for (i = 0; i < 70; i++) {
			w_one[i] = 0x52800000u | ((uint32_t)(i + 100u) << 5);
			code[i] = w_one[i];
			pats[i].words = &w_one[i];
			pats[i].masks = NULL;
			pats[i].len = 1;
		}
		/* Duplicate pattern at 80 and 90. */
		code[80] = w_dup[0];
		code[81] = w_dup[1];
		code[90] = w_dup[0];
		code[91] = w_dup[1];
		/* Masked-first unique pattern at 100 (anchor at word 1). */
		code[100] = 0x94000077u;
		code[101] = 0x528000a0u;
		code[102] = 0x90000041u;
		/* All-masked unique pattern at 120 (fallback in batch). */
		code[120] = 0x94000123u;
		code[121] = 0xb4000082u;

		pats[70] = (struct mkd_arm64_pat){ w_dup, NULL, 2 };
		pats[71] = (struct mkd_arm64_pat){ w_miss, NULL, 2 };
		pats[72] = (struct mkd_arm64_pat){ w_mid, m_mid, 3 };
		pats[73] = (struct mkd_arm64_pat){ w_allm, m_allm, 2 };

		CHECK(mkd_arm64_find_unique(code, TEST_LEN(code), w_dup, NULL,
		                            2) == NULL);
		CHECK(mkd_arm64_find_unique(code, TEST_LEN(code), w_miss, NULL,
		                            2) == NULL);
		CHECK(mkd_arm64_find_unique(code, TEST_LEN(code), w_mid, m_mid,
		                            3) == code + 100);
		CHECK(mkd_arm64_find_unique(code, TEST_LEN(code), w_allm,
		                            m_allm, 2) == code + 120);
		CHECK(mkd_arm64_find_unique(code, 2, w_mid, m_mid, 3) == NULL);
		CHECK(mkd_arm64_find_unique(NULL, 10, w_dup, NULL, 2) == NULL);

		mkd_arm64_find_batch(code, TEST_LEN(code), pats,
		                     TEST_LEN(pats), out);
		for (i = 0; i < 70; i++)
			CHECK(out[i] == code + i);
		CHECK(out[70] == NULL);
		CHECK(out[71] == NULL);
		CHECK(out[72] == code + 100);
		CHECK(out[73] == code + 120);

		/* Duplicate all-masked pattern rejected by both. */
		code[130] = 0x94000456u;
		code[131] = 0xb40000c2u;
		CHECK(mkd_arm64_find_unique(code, TEST_LEN(code), w_allm,
		                            m_allm, 2) == NULL);
		mkd_arm64_find_batch(code, TEST_LEN(code), pats,
		                     TEST_LEN(pats), out);
		CHECK(out[73] == NULL);
	}
}

static void
test_image_uuid(void)
{
	struct {
		struct mach_header_64 header;
		struct uuid_command uuid, duplicate;
	} image;
	uint8_t expected[16] = { 1, 2, 3 };
	size_t size = sizeof(image.header) + sizeof(image.uuid), i;
	void *appkit;
	Class win_cls, obj_cls;
	Method m;

	memset(&image, 0, sizeof(image));
	image.header.magic = MH_MAGIC_64;
	image.header.ncmds = 1;
	image.header.sizeofcmds = sizeof(image.uuid);
	image.uuid.cmd = LC_UUID;
	image.uuid.cmdsize = sizeof(image.uuid);
	memcpy(image.uuid.uuid, expected, sizeof(expected));
	CHECK(mkd_image_uuid(&image, size, expected));
	for (i = 0; i < size; i++)
		CHECK(!mkd_image_uuid(&image, i, expected));
	image.uuid.uuid[15] = 1;
	CHECK(!mkd_image_uuid(&image, size, expected));
	image.uuid.uuid[15] = 0;
	image.uuid.cmdsize = 0;
	CHECK(!mkd_image_uuid(&image, size, expected));
	image.uuid.cmdsize = 12; /* misaligned % 8 != 0 */
	CHECK(!mkd_image_uuid(&image, size, expected));
	image.uuid.cmdsize = UINT32_MAX;
	CHECK(!mkd_image_uuid(&image, size, expected));
	image.uuid.cmdsize = sizeof(image.uuid);
	image.header.ncmds = 2;
	CHECK(!mkd_image_uuid(&image, size, expected));
	image.duplicate = image.uuid;
	image.header.sizeofcmds += sizeof(image.duplicate);
	CHECK(!mkd_image_uuid(&image, sizeof(image), expected));
	image.duplicate.cmd = LC_SOURCE_VERSION;
	image.duplicate.cmdsize = 0;
	CHECK(!mkd_image_uuid(&image, sizeof(image), expected));
	image.header.ncmds = 0;
	CHECK(!mkd_image_uuid(&image, sizeof(image), expected));
	CHECK(!mkd_image_uuid(NULL, size, expected));
	CHECK(!mkd_image_uuid(&image, size, NULL));

	CHECK(!mkd_symbol_uuid(NULL, expected));
	CHECK(!mkd_symbol_in_image(NULL, "/usr/lib/"));
	CHECK(!mkd_symbol_in_image((const void *)&puts, ""));
	CHECK(mkd_symbol_in_image((const void *)&puts, "/usr/lib/"));
	CHECK(!mkd_symbol_in_image((const void *)&puts,
	                           "/System/Library/Frameworks/"));

	/* mkd_appkit_implementation & mkd_appkit_method */
	CHECK(!mkd_appkit_implementation(NULL));
	CHECK(!mkd_appkit_implementation((IMP)puts));
	CHECK(!mkd_appkit_method(Nil, "close", "v16@0:8", 0));
	appkit = dlopen("/System/Library/Frameworks/AppKit.framework/"
	                "Versions/C/AppKit",
	                RTLD_LAZY);
	CHECK(appkit != NULL);
	win_cls = objc_getClass("NSWindow");
	obj_cls = objc_getClass("NSObject");
	CHECK(win_cls != Nil && obj_cls != Nil);
	m = mkd_appkit_method(win_cls, "orderOut:", "v24@0:8@16", 0);
	CHECK(m != NULL);
	CHECK(mkd_appkit_implementation(method_getImplementation(m)));
	CHECK(!mkd_appkit_method(win_cls, "orderOut:", "v16@0:8", 0));
	CHECK(!mkd_appkit_method(obj_cls, "init", "@16@0:8", 0));
	CHECK(!mkd_appkit_implementation((IMP)puts));
	CHECK(!mkd_appkit_implementation((IMP)test_image_uuid));
	dlclose(appkit);
}

/* --- Part 3: notification-owner.c --- */

struct thin_fixture {
	struct mach_header_64 header;
	struct segment_command_64 segment;
	struct section_64 section[2];
	uint32_t code[17];
	char selector[24];
};

static void
build_thin(struct thin_fixture *f, int with_pad, int with_sel)
{
	memset(f, 0, sizeof(*f));
	f->header.magic = MH_MAGIC_64;
	f->header.cputype = CPU_TYPE_ARM64;
	f->header.filetype = MH_EXECUTE;
	f->header.ncmds = 1;
	f->header.sizeofcmds = sizeof(f->segment) + sizeof(f->section);
	f->segment.cmd = LC_SEGMENT_64;
	f->segment.cmdsize = f->header.sizeofcmds;
	f->segment.nsects = 2;
	strcpy(f->section[0].sectname, "__text");
	strcpy(f->section[0].segname, "__TEXT");
	f->section[0].offset = (uint32_t)offsetof(struct thin_fixture, code);
	f->section[0].size = sizeof(f->code);
	strcpy(f->section[1].sectname, "__objc_methname");
	strcpy(f->section[1].segname, "__TEXT");
	f->section[1].offset =
		(uint32_t)offsetof(struct thin_fixture, selector);
	f->section[1].size = sizeof(f->selector);
	if (with_pad)
		memcpy(f->code, mkd_test_padding_sequence, sizeof(f->code));
	if (with_sel)
		strcpy(f->selector, "_revealedMenuBarHeight");
}

static void
write_inplace(const char *path, const void *buf, size_t len, long mtime_delta)
{
	struct stat st;
	struct timeval tv[2];
	int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	size_t off = 0;

	CHECK(fd >= 0);
	while (off < len) {
		ssize_t n = write(fd, (const char *)buf + off, len - off);
		CHECK(n > 0);
		off += (size_t)n;
	}
	CHECK(fstat(fd, &st) == 0 && close(fd) == 0);
	if (mtime_delta) {
		tv[0].tv_sec = st.st_mtimespec.tv_sec + mtime_delta;
		tv[0].tv_usec = 0;
		tv[1].tv_sec = st.st_mtimespec.tv_sec + mtime_delta;
		tv[1].tv_usec = 0;
		CHECK(utimes(path, tv) == 0);
	}
}

static void
test_chunk_carry_boundary(const char *dir)
{
	static const size_t straddle[] = { 4096 - 1, 4096 - 11, 4096 - 22,
	                                   8192 - 12, 32768 - 11 };
	static const char sel[] = "_revealedMenuBarHeight";
	const size_t meth_off = 4096;
	const size_t meth_sz = 36864;
	const size_t text_off = meth_off + meth_sz;
	const size_t text_sz = 4200; /* > HDR_CAP to test tdyn read_buf */
	const size_t total = text_off + text_sz;
	unsigned char *buf = calloc(1, total);
	struct mach_header_64 *h;
	struct segment_command_64 *sg;
	struct section_64 *sc;
	char p[PATH_MAX];
	size_t i;

	CHECK(buf != NULL);
	h = (struct mach_header_64 *)buf;
	sg = (struct segment_command_64 *)(h + 1);
	sc = (struct section_64 *)(sg + 1);
	h->magic = MH_MAGIC_64;
	h->cputype = CPU_TYPE_ARM64;
	h->filetype = MH_EXECUTE;
	h->ncmds = 1;
	h->sizeofcmds = sizeof(*sg) + 2 * sizeof(*sc);
	sg->cmd = LC_SEGMENT_64;
	sg->cmdsize = h->sizeofcmds;
	sg->nsects = 2;
	strcpy(sc[0].sectname, "__text");
	strcpy(sc[0].segname, "__TEXT");
	sc[0].offset = (uint32_t)text_off;
	sc[0].size = text_sz;
	strcpy(sc[1].sectname, "__objc_methname");
	strcpy(sc[1].segname, "__TEXT");
	sc[1].offset = (uint32_t)meth_off;
	sc[1].size = meth_sz;
	memcpy(buf + text_off + 2048, mkd_test_padding_sequence,
	       17 * sizeof(uint32_t));

	/* Absent selector in large >32KB __objc_methname returns 0. */
	snprintf(p, sizeof(p), "%s/carry-absent", dir);
	test_write_bytes(p, buf, total, 0644);
	CHECK(!mkd_notification_owner_image(p));

	/* Selector straddling 4KB HDR_CAP and 32KB boundaries returns 1. */
	for (i = 0; i < TEST_LEN(straddle); i++) {
		memset(buf + meth_off, 'x', meth_sz);
		memcpy(buf + meth_off + straddle[i], sel, sizeof(sel));
		snprintf(p, sizeof(p), "%s/carry-%zu", dir, i);
		test_write_bytes(p, buf, total, 0644);
		CHECK(mkd_notification_owner_image(p));
		CHECK(!mkd_status_client_image(p));
	}
	free(buf);
}

static void
test_fat_and_malformed(const char *dir)
{
	struct fat_multi {
		struct fat_header fat;
		struct fat_arch arch[3];
		struct mach_header_64 x86_hdr;
		struct {
			struct mach_header_64 header;
			struct {
				struct dylib_command cmd;
				char path[80];
			} dylib;
		} arm_cli;
	} fm;
	struct thin_fixture bad;
	char p[PATH_MAX];

	/* Multi-slice fat Mach-O: slice 0 x86_64, slice 1 out-of-bounds,
	 * slice 2 arm64 with LC_LOAD_WEAK_DYLIB MenuBarClient. */
	memset(&fm, 0, sizeof(fm));
	fm.fat.magic = FAT_CIGAM;
	fm.fat.nfat_arch = OSSwapHostToBigInt32(3);
	fm.arch[0].cputype = OSSwapHostToBigInt32(CPU_TYPE_X86_64);
	fm.arch[0].offset = OSSwapHostToBigInt32(
		(uint32_t)offsetof(struct fat_multi, x86_hdr));
	fm.arch[0].size = OSSwapHostToBigInt32((uint32_t)sizeof(fm.x86_hdr));
	fm.arch[1].cputype = OSSwapHostToBigInt32(CPU_TYPE_ARM64);
	fm.arch[1].offset = OSSwapHostToBigInt32(0x100000u);
	fm.arch[1].size = OSSwapHostToBigInt32(0x1000u);
	fm.arch[2].cputype = OSSwapHostToBigInt32(CPU_TYPE_ARM64);
	fm.arch[2].offset = OSSwapHostToBigInt32(
		(uint32_t)offsetof(struct fat_multi, arm_cli));
	fm.arch[2].size = OSSwapHostToBigInt32((uint32_t)sizeof(fm.arm_cli));

	fm.x86_hdr.magic = MH_MAGIC_64;
	fm.x86_hdr.cputype = CPU_TYPE_X86_64;
	fm.x86_hdr.filetype = MH_EXECUTE;
	fm.arm_cli.header.magic = MH_MAGIC_64;
	fm.arm_cli.header.cputype = CPU_TYPE_ARM64;
	fm.arm_cli.header.filetype = MH_EXECUTE;
	fm.arm_cli.header.ncmds = 1;
	fm.arm_cli.header.sizeofcmds = sizeof(fm.arm_cli.dylib);
	fm.arm_cli.dylib.cmd.cmd = LC_LOAD_WEAK_DYLIB;
	fm.arm_cli.dylib.cmd.cmdsize = sizeof(fm.arm_cli.dylib);
	fm.arm_cli.dylib.cmd.dylib.name.offset = sizeof(fm.arm_cli.dylib.cmd);
	strcpy(fm.arm_cli.dylib.path, "/System/Library/PrivateFrameworks/"
	                              "MenuBarClient.framework/MenuBarClient");
	snprintf(p, sizeof(p), "%s/fat-multi", dir);
	test_write_bytes(p, &fm, sizeof(fm), 0644);
	CHECK(!mkd_notification_owner_image(p));
	CHECK(mkd_status_client_image(p));

	/* Missing NUL in LC_LOAD_DYLIB name rejected. */
	memset(fm.arm_cli.dylib.path, 'A', sizeof(fm.arm_cli.dylib.path));
	snprintf(p, sizeof(p), "%s/fat-nonul", dir);
	test_write_bytes(p, &fm, sizeof(fm), 0644);
	CHECK(!mkd_status_client_image(p));

	/* Malformed thin headers: empty, truncated, bad cmdsize/nsects/sec. */
	snprintf(p, sizeof(p), "%s/mal-empty", dir);
	test_write_bytes(p, "", 0, 0644);
	CHECK(!mkd_notification_owner_image(p));
	CHECK(!mkd_notification_owner_image(NULL));

	build_thin(&bad, 1, 1);
	snprintf(p, sizeof(p), "%s/mal-trunc", dir);
	test_write_bytes(p, &bad, 16, 0644);
	CHECK(!mkd_notification_owner_image(p));

	build_thin(&bad, 1, 1);
	bad.header.sizeofcmds = 0x100000u;
	snprintf(p, sizeof(p), "%s/mal-sizeofcmds", dir);
	test_write_bytes(p, &bad, sizeof(bad), 0644);
	CHECK(!mkd_notification_owner_image(p));

	build_thin(&bad, 1, 1);
	bad.segment.cmdsize = 4; /* < sizeof(load_command) */
	snprintf(p, sizeof(p), "%s/mal-cmdsize", dir);
	test_write_bytes(p, &bad, sizeof(bad), 0644);
	CHECK(!mkd_notification_owner_image(p));

	build_thin(&bad, 1, 1);
	bad.segment.nsects = 9999; /* overflows cmdsize */
	snprintf(p, sizeof(p), "%s/mal-nsects", dir);
	test_write_bytes(p, &bad, sizeof(bad), 0644);
	CHECK(!mkd_notification_owner_image(p));

	build_thin(&bad, 1, 1);
	bad.section[0].size = 0x100000u; /* section overflows file */
	snprintf(p, sizeof(p), "%s/mal-secovf", dir);
	test_write_bytes(p, &bad, sizeof(bad), 0644);
	CHECK(!mkd_notification_owner_image(p));

	build_thin(&bad, 1, 1);
	bad.section[0].offset += 1; /* unaligned __text */
	bad.section[0].size -= 1;
	snprintf(p, sizeof(p), "%s/mal-unalign", dir);
	test_write_bytes(p, &bad, sizeof(bad), 0644);
	CHECK(!mkd_notification_owner_image(p));

	build_thin(&bad, 1, 1);
	bad.header.filetype = MH_DYLIB;
	snprintf(p, sizeof(p), "%s/mal-dylib", dir);
	test_write_bytes(p, &bad, sizeof(bad), 0644);
	CHECK(!mkd_notification_owner_image(p));
}

static void
test_notification_owner(const char *self_path, const char *live_nc)
{
	const char *prev_tmp = getenv("TMPDIR");
	char saved_tmp[PATH_MAX], tmpdir[PATH_MAX], path[PATH_MAX];
	int had_tmp = 0;
	struct thin_fixture good, bad;
	unsigned char bigger[sizeof(good) + 64];

	if (prev_tmp) {
		CHECK(snprintf(saved_tmp, sizeof(saved_tmp), "%s", prev_tmp) <
		      (int)sizeof(saved_tmp));
		had_tmp = 1;
	}
	test_mkdtemp(tmpdir, sizeof(tmpdir), "mkd-bincontract");
	CHECK(setenv("TMPDIR", tmpdir, 1) == 0);

	/* Shared padding sequence sanity. */
	CHECK(mkd_notification_padding(mkd_test_padding_sequence, 17) == 5);
	CHECK(!mkd_notification_padding(mkd_test_padding_sequence, 16));

	build_thin(&good, 1, 1);
	build_thin(&bad, 0, 1);
	snprintf(path, sizeof(path), "%s/owner-cache", tmpdir);

	/* First hit + cached hit + self rejected. */
	write_inplace(path, &good, sizeof(good), 0);
	CHECK(mkd_notification_owner_image(path));
	CHECK(mkd_notification_owner_image(path));
	CHECK(!mkd_notification_owner_image(self_path));

	/* Cache invalidation on size change (same inode). */
	memset(bigger, 0, sizeof(bigger));
	memcpy(bigger, &bad, sizeof(bad));
	write_inplace(path, bigger, sizeof(bigger), 0);
	CHECK(!mkd_notification_owner_image(path));

	/* Restore good image (size changes back -> invalidated). */
	write_inplace(path, &good, sizeof(good), 0);
	CHECK(mkd_notification_owner_image(path));

	/* Cache invalidation on mtime change with identical size & inode. */
	write_inplace(path, &bad, sizeof(bad), 2);
	CHECK(!mkd_notification_owner_image(path));
	write_inplace(path, &good, sizeof(good), 4);
	CHECK(mkd_notification_owner_image(path));

	CHECK(unlink(path) == 0 && !mkd_notification_owner_image(path));
	if (live_nc)
		CHECK(mkd_notification_owner_image(live_nc));

	test_chunk_carry_boundary(tmpdir);
	test_fat_and_malformed(tmpdir);
	test_rmtree(tmpdir);
	if (had_tmp)
		CHECK(setenv("TMPDIR", saved_tmp, 1) == 0);
	else
		CHECK(unsetenv("TMPDIR") == 0);
}

static int
run_binary_contract(const char *nc_path)
{
	char self_path[PATH_MAX];
	uint32_t psz = (uint32_t)sizeof(self_path);

	CHECK(_NSGetExecutablePath(self_path, &psz) == 0);
	test_code_page();
	test_arm64_matchers();
	test_image_uuid();
	test_notification_owner(self_path, nc_path);
	puts("PASS: code-page, image-uuid, arm64-match and notification-owner "
	     "binary contracts");
	return 0;
}

MKD_BINARY_CONTRACT_MAIN(run_binary_contract)
