/* WindowServer menu-bar visibility answer while outputs are retired.
 * Matched dynamically against the loaded SkyLight image (macOS 27.2.1 / 26B131). */
#include <CoreGraphics/CoreGraphics.h>
#include <ptrauth.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "arm64-match.h"
#include "code-page.h"
#include "companion-trace.h"
#include "companions.h"
#include "menu-visibility.h"
#include "reveal-notice.h"
#include "server-companions.h"
#include "server-skylight.h"
#include "server-visibility.h"

static struct mak4_menu_visibility state;
static uint32_t *cached_target;
static const uint32_t *cached_reply;
static const uint32_t *cached_stationary;
static void **cached_session;
static uint32_t saved_words[4];

__attribute__((used, visibility("hidden"))) uintptr_t mak4_visibility_output;
__attribute__((used, visibility("hidden"))) uintptr_t mak4_visibility_reply;

__attribute__((used, visibility("hidden"))) int
mak4_visibility_answer(uint8_t *space)
{
	return mak4_menu_visibility_answer(&state, space);
}

/* Entered by branch inside __XIsMenuBarVisibleOnSpace (26B131):
 * x20 Space, x19 reply, x21 dead on entry (loaded here before stationary call).
 * x30 is saved/restored by __XIsMenuBarVisibleOnSpace's frame. */
__asm__(
    ".text\n"
    ".p2align 2\n"
    ".private_extern _mak4_visibility_stub\n"
    "_mak4_visibility_stub:\n"
    "ldr x8,[x20,#0x58]\n"
    "cbz x8,1f\n"
    "ldr x21,[x8,#0x960]\n"
    "mov x0,x20\n"
    "adrp x16,_mak4_visibility_output@PAGE\n"
    "ldr x16,[x16,_mak4_visibility_output@PAGEOFF]\n"
    "br x16\n"
    "1:\n"
    "mov x0,x20\n"
    "bl _mak4_visibility_answer\n"
    "mov w8,w0\n"
    "adrp x16,_mak4_visibility_reply@PAGE\n"
    "ldr x16,[x16,_mak4_visibility_reply@PAGEOFF]\n"
    "br x16\n"
);
extern void mak4_visibility_stub(void);

static uint32_t *
site(const char **error)
{
	/* __XIsMenuBarVisibleOnSpace (26B131):
	 *   ldr x8, [x20, #0x58]    (Space output)
	 *   cbz x8, #imm            (null output -> reply +0x24)
	 *   ldr x21, [x8, #0x960]   (window flags, bit 60)
	 *   mov x0, x20
	 *   bl  #imm                (stationary)
	 */
	static const uint32_t words[] = {
		0xf9402e88u, 0xb4000008u, 0xf944b115u, 0xaa1403e0u, 0x94000000u
	};
	static const uint32_t masks[] = {
		0xffffffffu, 0xff00001fu, 0xffffffffu, 0xffffffffu, 0xfc000000u
	};
	static const uint32_t chain_words[] = {
		0xf9401129u, /* ldr x9, [x9, #0x20] */
		0xf9406d29u, /* ldr x9, [x9, #0xd8] */
		0xf9412129u, /* ldr x9, [x9, #0x240] */
		0xfd404280u, /* ldr d0, [x20, #0x80] */
		0xfd407121u, /* ldr d1, [x9, #0xe0] */
		0x1e612000u, /* fcmp d0, d1 */
		0x1e614c00u  /* fcsel d0, d0, d1, mi */
	};
	static const uint32_t reply_words[] = {
		0x39009268u, /* strb w8, [x19, #0x24] */
		0xb900227fu  /* str wzr, [x19, #0x20] */
	};
	const uint32_t *text, *match, *reply, *stationary;
	void **session;
	int64_t disp;
	size_t count;

	if (cached_target)
		return cached_target;
	if (!mak4_skylight_text(&text, &count)) {
		if (error)
			*error = "SkyLight image is not admitted; "
			    "menu-bar visibility left to WindowServer";
		return NULL;
	}
	match = mak4_arm64_find_unique(text, count, words, masks, 5);
	if (!match || (size_t)(match - text) + 16 > count ||
	    (match[5] & 0xff00001fu) != 0x34000000u ||
	    memcmp(match + 9, chain_words, sizeof(chain_words)) != 0) {
		if (error)
			*error = "SkyLight menu-bar visibility does not match "
			    "its recovered instructions";
		return NULL;
	}
	disp = mak4_arm64_sext((match[1] >> 5) & 0x7ffffu, 19);
	reply = match + 1 + disp;
	stationary = mak4_arm64_branch_target(match + 4);
	session = (void **)mak4_arm64_adrp_ldr64(match + 7);
	if (reply < text || (size_t)(reply - text) + 2 > count ||
	    memcmp(reply, reply_words, sizeof(reply_words)) != 0 ||
	    !stationary || !session) {
		if (error)
			*error = "SkyLight menu-bar visibility targets do not "
			    "match their recovered contract";
		return NULL;
	}
	memcpy(saved_words, match, sizeof(saved_words));
	cached_reply = reply;
	cached_stationary = stationary;
	cached_session = session;
	cached_target = (uint32_t *)match;
	return cached_target;
}

struct mak4_menu_visibility *
mak4_server_visibility_state(void)
{
	return &state;
}

int
mak4_server_visibility_installed(void)
{
	uint32_t *target = site(NULL);

	return target && !memcmp(target, mak4_code_jump,
	    sizeof(mak4_code_jump));
}

const char *
mak4_server_visibility_install(
    void (*patch)(uint32_t *, const uint32_t *, size_t))
{
	const char *error = NULL;
	uint32_t *target, words[4];
	uintptr_t stub;

	if (!(target = site(&error)))
		return error;
	state.session = cached_session;
	state.stationary = ptrauth_sign_unauthenticated(
	    (void *)cached_stationary, ptrauth_key_function_pointer, 0);
	mak4_visibility_output = (uintptr_t)(target + 4);
	mak4_visibility_reply = (uintptr_t)cached_reply;
	if (!mak4_server_visibility_installed()) {
		state.answers = 0;
		state.visible = 0;
	}
	stub = (uintptr_t)ptrauth_strip((void *)mak4_visibility_stub,
	    ptrauth_key_function_pointer);
	words[0] = mak4_code_jump[0];
	words[1] = mak4_code_jump[1];
	words[2] = (uint32_t)stub;
	words[3] = (uint32_t)(stub >> 32);
	patch(target, words, 4);
	return NULL;
}

const char *
mak4_server_visibility_remove(
    void (*patch)(uint32_t *, const uint32_t *, size_t))
{
	const char *error = NULL;
	uint32_t *target;

	if (!mak4_server_visibility_installed())
		return NULL;
	if (!(target = site(&error)))
		return error;
	patch(target, saved_words, 4);
	return NULL;
}
