/* Redirect __DATA_CONST,__auth_got slots via __TEXT,__auth_stubs. */
#include <mach-o/dyld.h>
#include <mach-o/getsect.h>
#include <mach-o/loader.h>
#include <mach/mach.h>
#include <ptrauth.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "../menubar/arm64-match.h"
#include "../menubar/code-page.h"
#include "import-page.h"
#define HDR ((const struct mach_header_64 *)_dyld_get_image_header(0))
static struct pstub {
	void **slot;
	uint32_t *stub, saved[4];
} ps[32];
static struct pstub *
find_ps(void **slot)
{
	size_t i;
	for (i = 0; i < 32; i++)
		if (ps[i].slot == slot)
			return &ps[i];
	return 0;
}
void **
import_page_find_slot(void *tgt)
{
	const struct mach_header_64 *h = HDR;
	unsigned long sz = 0, i;
	void **sec = h ? (void **)getsectiondata(h, "__DATA_CONST",
	                                         "__auth_got", &sz) :
	                 0;
	void *w = ptrauth_strip(tgt, ptrauth_key_asia);
	for (i = 0; sec && i < sz / 8; i++)
		if (ptrauth_strip(sec[i], ptrauth_key_asia) == w)
			return &sec[i];
	return 0;
}
static kern_return_t
patch_stub(uint32_t *st, const uint32_t w[4])
{
	size_t f = (vm_page_size - ((uintptr_t)st & (vm_page_size - 1))) / 4;
	int ke = 0, bad;
	bad = f >= 4 ? !!mak4_code_page_patch(st, w, 4, &ke) :
	               mak4_code_page_patch(st, w, f, &ke) ||
	                       mak4_code_page_patch(st + f, w + f, 4 - f, &ke);
	return bad ? (ke ? (kern_return_t)ke : KERN_PROTECTION_FAILURE) : 0;
}
static kern_return_t
write_jmp(uint32_t *st, void *v)
{
	uint32_t j[4];
	return mak4_code_jump_words(j, ptrauth_strip(v, ptrauth_key_asia)),
	       patch_stub(st, j);
}
kern_return_t
import_page_write(void **slot, void *val)
{
	const struct mach_header_64 *h = HDR;
	struct pstub *e = find_ps(slot);
	unsigned long sz = 0, i;
	uint32_t *sts, *st = 0;
	kern_return_t kr;
	if (e) {
		if (*slot != val)
			return write_jmp(e->stub, val);
		if (!(kr = patch_stub(e->stub, e->saved)))
			e->slot = 0;
		return kr;
	}
	if (*slot == val)
		return 0;
	if (!(e = find_ps(0)))
		return KERN_RESOURCE_SHORTAGE;
	sts = h ? (uint32_t *)getsectiondata(h, "__TEXT", "__auth_stubs",
	                                     &sz) :
	          0;
	for (i = 0; sts && !st && i + 4 <= sz / 4; i += 4) {
		uint32_t *s = sts + i;
		if ((s[0] & 0x9f00001fU) == 0x90000011U &&
		    (s[1] & 0xffc003ffU) == 0x91000231U &&
		    s[2] == 0xf9400230U && s[3] == 0xd71f0a11U &&
		    mak4_arm64_adrp_add(s) == (uintptr_t)slot)
			st = s;
	}
	if (!st)
		return KERN_INVALID_ADDRESS;
	if (memcpy(e->saved, st, 16), (kr = write_jmp(st, val)))
		return kr;
	return e->slot = slot, e->stub = st, 0;
}
kern_return_t
import_page_redirect(void **slot, void *rep, void **saved_out)
{
	if (saved_out)
		*saved_out = *slot;
	return import_page_write(slot,
	                         ptrauth_sign_unauthenticated(
					 ptrauth_strip(rep, ptrauth_key_asia),
					 ptrauth_key_asia, slot));
}
