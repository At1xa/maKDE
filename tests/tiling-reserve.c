#include <libkern/OSCacheControl.h>
#include <mach-o/fat.h>
#include <mach-o/loader.h>
#include <mach/mach.h>
#include <ptrauth.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#include "../src/menubar/code-page.h"
#include "../src/menubar/image-uuid.h"
#include "../src/overview/tiling-reserve.h"

#define ARM64_NOP 0xd503201fu
#define ARM64_MOV_W3_1 0x52800023u

#define CHECK(expr)                                                        \
        do {                                                               \
                if (!(expr)) {                                             \
                        fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, \
                                #expr);                                    \
                        return 1;                                          \
                }                                                          \
        } while (0)

static const uint8_t wm_uuid[16] = { 0xda, 0x71, 0x53, 0x08, 0xd7, 0x0a,
                                     0x37, 0xc0, 0xb0, 0x20, 0x14, 0x31,
                                     0xa9, 0x9e, 0x41, 0xa1 };

static const uint32_t pat_guard[] = { 0x12000008u, 0x3901a668u, 0x6b0802dfu,
                                      0x54000160u, 0xaa1303e0u, 0xaa1303e1u };
static const uint32_t pat_reconfig[] = {
	0x6d03ac0au, 0x6d04bc0du, 0x6d480be0u,
	0x6d05a802u, 0x6d06b800u, 0xfd403fe0u
};
static const uint32_t pat_reconfig_dock[] = { 0x6d410fe0u, 0x6d088c02u,
                                              0xfd004c00u, 0xb94037e8u,
                                              0x39028008u, 0x39028415u };
static const uint32_t pat_hiding[] = { 0x1e6029cdu, 0x1e603948u, 0x9100077bu,
                                       0xa941539au, 0xfd40278cu, 0x6d49278bu,
                                       0x39428397u, 0x39428796u, 0x39432398u };
static const uint32_t pat_setdock[] = { 0xa90c7bfdu, 0x910303fdu, 0x29058be1u,
                                        0x4ea11c28u, 0x4ea01c09u, 0xaa0003f3u,
                                        0xf9401815u, 0xaa1503e0u };
static const uint32_t pat_dsc[] = { 0xaa0003e2u, 0x120002a3u, 0xaa1403e0u,
                                    0xad4003e2u, 0x4ea81d01u, 0x4ea91d23u };

static uint32_t
bswap32(uint32_t v)
{
	return ((v & 0xff000000u) >> 24) | ((v & 0x00ff0000u) >> 8) |
	       ((v & 0x0000ff00u) << 8) | ((v & 0x000000ffu) << 24);
}

static int
test_parse(void)
{
	uint32_t top = 99, bot = 99;
	int nd = 99;

	CHECK(mak4_tiling_reserve_parse("36 0 1", &top, &bot, &nd) == 1);
	CHECK(top == 36 && bot == 0 && nd == 1);

	CHECK(mak4_tiling_reserve_parse("0 48 0", &top, &bot, &nd) == 1);
	CHECK(top == 0 && bot == 48 && nd == 0);

	CHECK(mak4_tiling_reserve_parse("256 256 1", &top, &bot, &nd) == 1);
	CHECK(top == 256 && bot == 256 && nd == 1);

	CHECK(mak4_tiling_reserve_parse("36 0", &top, &bot, &nd) == 1);
	CHECK(top == 36 && bot == 0 && nd == 0);

	CHECK(mak4_tiling_reserve_parse(NULL, &top, &bot, &nd) == 0);
	CHECK(mak4_tiling_reserve_parse("", &top, &bot, &nd) == 0);
	CHECK(mak4_tiling_reserve_parse("36", &top, &bot, &nd) == 0);
	CHECK(mak4_tiling_reserve_parse("36 0 2", &top, &bot, &nd) == 0);
	CHECK(mak4_tiling_reserve_parse("257 0 0", &top, &bot, &nd) == 0);
	CHECK(mak4_tiling_reserve_parse("0 257 0", &top, &bot, &nd) == 0);
	CHECK(mak4_tiling_reserve_parse("-1 0 0", &top, &bot, &nd) == 0);
	CHECK(mak4_tiling_reserve_parse("36  0", &top, &bot, &nd) == 0);
	CHECK(mak4_tiling_reserve_parse("36 0 ", &top, &bot, &nd) == 0);
	CHECK(mak4_tiling_reserve_parse(" 36 0", &top, &bot, &nd) == 0);
	CHECK(mak4_tiling_reserve_parse("36 0 1 0", &top, &bot, &nd) == 0);
	CHECK(mak4_tiling_reserve_parse("abc 0", &top, &bot, &nd) == 0);
	return 0;
}

static int
test_admit_synthetic(void)
{
	uint32_t buf[96];
	struct mak4_tiling_sites s;

	memset(buf, 0, sizeof(buf));
	memcpy(buf + 4, pat_guard, sizeof(pat_guard));
	memcpy(buf + 16, pat_reconfig, sizeof(pat_reconfig));
	memcpy(buf + 28, pat_reconfig_dock, sizeof(pat_reconfig_dock));
	memcpy(buf + 40, pat_hiding, sizeof(pat_hiding));
	buf[50] = 0xd503237fu;
	memcpy(buf + 60, pat_setdock, sizeof(pat_setdock));
	memcpy(buf + 74, pat_dsc, sizeof(pat_dsc));

	CHECK(mak4_tiling_reserve_admit(buf, 96, &s) == 1);
	CHECK(s.guard == 7);
	CHECK(s.reconfig == 17);
	CHECK(s.reconfig_dock == 29);
	CHECK(s.hiding == 44);
	CHECK(s.setdock == 62);
	CHECK(s.dsc == 75);
	CHECK(buf[s.guard] == pat_guard[3]);
	CHECK(buf[s.dsc] == pat_dsc[1]);

	/* Missing pacibsp prologue at setdock - 12 must fail closed. */
	buf[50] = 0;
	CHECK(mak4_tiling_reserve_admit(buf, 96, &s) == 0);
	buf[50] = 0xd503237fu;

	/* Duplicate pattern must fail closed. */
	memcpy(buf + 84, pat_guard, sizeof(pat_guard));
	CHECK(mak4_tiling_reserve_admit(buf, 96, &s) == 0);

	/* Missing guard pattern must fail closed. */
	memset(buf + 84, 0, sizeof(pat_guard));
	memset(buf + 4, 0, sizeof(pat_guard));
	CHECK(mak4_tiling_reserve_admit(buf, 96, &s) == 0);
	memcpy(buf + 4, pat_guard, sizeof(pat_guard));

	/* Missing dsc pattern must fail closed. */
	memset(buf + 74, 0, sizeof(pat_dsc));
	CHECK(mak4_tiling_reserve_admit(buf, 96, &s) == 0);
	return 0;
}

static void
dummy_stub(void)
{
}

static int
test_guard_nop_patch(void)
{
	/* Wraps pat_guard[0..5] so s.guard (b.eq +0x2c) branches to word 17.
	 */
	static const uint32_t guard_stub[20] = {
		0xa9bf5bf3u, /* stp x19, x22, [sp, #-16]! */
		0xaa0203f3u, /* mov x19, x2 */
		0x2a0103f6u, /* mov w22, w1 */
		0x12000008u, /* and w8, w0, #1 */
		0x3901a668u, /* strb w8, [x19, #0x69] */
		0x6b0802dfu, /* cmp w22, w8 */
		0x54000160u, /* b.eq +0x2c -> word 17 */
		0xaa1303e0u, /* mov x0, x19 */
		0xaa1303e1u, /* mov x1, x19 */
		0x52800020u, /* mov w0, #1 (rebuilt) */
		0xa8c15bf3u, /* ldp x19, x22, [sp], #16 */
		0xd65f03c0u, /* ret */
		ARM64_NOP,   ARM64_NOP, ARM64_NOP,
		ARM64_NOP,   ARM64_NOP, 0x52800000u, /* mov w0, #0 (skipped) */
		0xa8c15bf3u, /* ldp x19, x22, [sp], #16 */
		0xd65f03c0u  /* ret */
	};
	const uint32_t *orig_pats[6] = {
		pat_guard + 3,  pat_reconfig + 1, pat_reconfig_dock + 1,
		pat_hiding + 4, pat_setdock + 2,  pat_dsc + 1
	};
	uint32_t *page, *sites_ptr[6], jw[4], w;
	struct mak4_tiling_sites s, s2;
	uint8_t dc[0x80];
	int (*fn)(int, int, uint8_t *);
	int ke = 0, i;

	page = mmap(NULL, vm_page_size, PROT_READ | PROT_WRITE,
	            MAP_PRIVATE | MAP_ANON, -1, 0);
	CHECK(page != MAP_FAILED);
	memset(page, 0, vm_page_size);
	memcpy(page, guard_stub, sizeof(guard_stub));
	memcpy(page + 24, pat_reconfig, sizeof(pat_reconfig));
	memcpy(page + 36, pat_reconfig_dock, sizeof(pat_reconfig_dock));
	memcpy(page + 48, pat_hiding, sizeof(pat_hiding));
	page[60] = 0xd503237fu;
	memcpy(page + 70, pat_setdock, sizeof(pat_setdock));
	memcpy(page + 84, pat_dsc, sizeof(pat_dsc));
	CHECK(mak4_tiling_reserve_admit(page, 128, &s) == 1);
	CHECK(s.guard == 6 && s.reconfig == 25 && s.reconfig_dock == 37 &&
	      s.hiding == 52 && s.setdock == 72 && s.dsc == 85);
	sys_icache_invalidate(page, vm_page_size);
	CHECK(!mprotect(page, vm_page_size, PROT_READ | PROT_EXEC));
	fn = (int (*)(int, int, uint8_t *))ptrauth_sign_unauthenticated(
		(void *)page, ptrauth_key_function_pointer, 0);

	/* Unpatched guard skips rebuild when old_ah == new_ah. */
	memset(dc, 0, sizeof(dc));
	CHECK(fn(1, 1, dc) == 0 && dc[0x69] == 1);
	CHECK(fn(0, 0, dc) == 0 && dc[0x69] == 0);
	CHECK(fn(1, 0, dc) == 1 && dc[0x69] == 1);

	/* Apply all 6 patches: guard NOP, 4 jump stubs, dsc mov w3, #1. */
	sites_ptr[0] = page + s.guard;
	sites_ptr[1] = page + s.reconfig;
	sites_ptr[2] = page + s.reconfig_dock;
	sites_ptr[3] = page + s.hiding;
	sites_ptr[4] = page + s.setdock;
	sites_ptr[5] = page + s.dsc;
	w = ARM64_NOP;
	CHECK(!mak4_code_page_patch(sites_ptr[0], &w, 1, &ke) && !ke);
	mak4_code_jump_words(jw, (const void *)dummy_stub);
	for (i = 1; i <= 4; i++) {
		CHECK(!mak4_code_page_patch(sites_ptr[i], jw, 4, &ke) && !ke);
		CHECK(mak4_code_is_jump(sites_ptr[i]));
	}
	w = ARM64_MOV_W3_1;
	CHECK(!mak4_code_page_patch(sites_ptr[5], &w, 1, &ke) && !ke);
	CHECK(page[s.guard] == ARM64_NOP && page[s.dsc] == ARM64_MOV_W3_1);

	/* NOP'd guard falls through even when old_ah == new_ah. */
	CHECK(fn(1, 1, dc) == 1 && dc[0x69] == 1);
	CHECK(fn(0, 0, dc) == 1 && dc[0x69] == 0);

	/* Restore all 6 sites in reverse order (5 down to 0). */
	for (i = 5; i >= 0; i--)
		CHECK(!mak4_code_page_patch(sites_ptr[i], orig_pats[i],
		                            (i == 0 || i == 5) ? 1 : 4, &ke) &&
		      !ke);
	CHECK(mak4_tiling_reserve_admit(page, 128, &s2) == 1 &&
	      memcmp(&s, &s2, sizeof(s)) == 0);
	CHECK(fn(1, 1, dc) == 0 && fn(0, 0, dc) == 0);

	/* Restore-time dirtying of [dc + 0x69] forces immediate rebuild. */
	dc[0x69] = 0;
	if (dc[0x69] == 0)
		dc[0x69] ^= 1u;
	CHECK(fn(0, dc[0x69], dc) == 1 && dc[0x69] == 0);

	CHECK(!munmap(page, vm_page_size));
	return 0;
}

static int
check_macho_slice(const uint8_t *img, size_t len)
{
	const struct mach_header_64 *hdr;
	const uint8_t *p, *end;
	uint32_t i, j;

	if (len < sizeof(*hdr))
		return 0;
	hdr = (const struct mach_header_64 *)img;
	if (hdr->magic != MH_MAGIC_64)
		return 0;
	if (!mak4_image_uuid(img, len, wm_uuid))
		return 0;
	p = img + sizeof(*hdr);
	end = p + hdr->sizeofcmds;
	if (end > img + len)
		return 0;
	for (i = 0; i < hdr->ncmds && p + sizeof(struct load_command) <= end;
	     i++) {
		const struct load_command *lc = (const struct load_command *)p;
		if (lc->cmd == LC_SEGMENT_64 &&
		    lc->cmdsize >= sizeof(struct segment_command_64)) {
			const struct segment_command_64 *seg =
				(const struct segment_command_64 *)p;
			const struct section_64 *sec =
				(const struct section_64 *)(seg + 1);
			for (j = 0; j < seg->nsects; j++) {
				if (!strcmp(sec[j].segname, "__TEXT") &&
				    !strcmp(sec[j].sectname, "__text")) {
					struct mak4_tiling_sites sites;
					size_t off = sec[j].offset;
					size_t sz = sec[j].size;
					const uint32_t *words =
						(const uint32_t *)(img + off);
					CHECK(off + sz <= len);
					CHECK(mak4_tiling_reserve_admit(
						      words,
						      sz / sizeof(uint32_t),
						      &sites) == 1);
					CHECK(sites.guard && sites.reconfig &&
					      sites.reconfig_dock &&
					      sites.hiding &&
					      sites.setdock >= 12u &&
					      sites.dsc);
					CHECK(words[sites.guard] ==
					              pat_guard[3] &&
					      words[sites.dsc] == pat_dsc[1]);
					return 0;
				}
			}
		}
		if (lc->cmdsize < sizeof(struct load_command))
			break;
		p += lc->cmdsize;
	}
	return 0;
}

static int
test_real_wm(void)
{
	const char *path =
		"/System/Library/CoreServices/WindowManager.app/Contents/"
		"MacOS/WindowManager";
	FILE *fp = fopen(path, "rb");
	long sz;
	uint8_t *buf;
	uint32_t magic;
	int rc = 0;

	if (!fp)
		return 0;
	if (fseek(fp, 0, SEEK_END) != 0 || (sz = ftell(fp)) <= 0 ||
	    fseek(fp, 0, SEEK_SET) != 0) {
		fclose(fp);
		return 0;
	}
	buf = malloc((size_t)sz);
	if (!buf) {
		fclose(fp);
		return 1;
	}
	if (fread(buf, 1, (size_t)sz, fp) != (size_t)sz) {
		free(buf);
		fclose(fp);
		return 0;
	}
	fclose(fp);
	if ((size_t)sz >= 4) {
		memcpy(&magic, buf, 4);
		if (magic == FAT_CIGAM &&
		    (size_t)sz >= sizeof(struct fat_header)) {
			const struct fat_header *fh =
				(const struct fat_header *)buf;
			uint32_t n = bswap32(fh->nfat_arch), i;
			const struct fat_arch *fa =
				(const struct fat_arch *)(fh + 1);
			for (i = 0; i < n; i++) {
				uint32_t off = bswap32(fa[i].offset);
				uint32_t len = bswap32(fa[i].size);
				if ((size_t)off + (size_t)len <= (size_t)sz)
					rc |= check_macho_slice(buf + off,
					                        len);
			}
		} else if (magic == MH_MAGIC_64) {
			rc |= check_macho_slice(buf, (size_t)sz);
		}
	}
	free(buf);
	return rc;
}

int
main(void)
{
	char status[256];

	CHECK(test_parse() == 0);
	CHECK(test_admit_synthetic() == 0);
	CHECK(test_guard_nop_patch() == 0);
	CHECK(test_real_wm() == 0);

	/* Fail closed outside WindowManager. */
	CHECK(mak4_tiling_reserve_apply(36, 0, 1) == 0);
	CHECK(mak4_tiling_reserve_active() == 0);
	CHECK(mak4_tiling_reserve_status(status, sizeof(status)) > 0);
	CHECK(strncmp(status, "tiling=0 ", 9) == 0);
	CHECK(mak4_tiling_reserve_apply(0, 0, 0) == 1);
	CHECK(mak4_tiling_reserve_active() == 0);

	puts("PASS: tiling-reserve");
	return 0;
}
