/* WindowServer menu-bar visibility answer while outputs are retired.
 * SkyLight UUID 995bcbdd-5656-3d16-bfa1-0ab357c2a13e. */
#include <CoreGraphics/CoreGraphics.h>
#include <ptrauth.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "code-page.h"
#include "companion-trace.h"
#include "companions.h"
#include "menu-visibility.h"
#include "reveal-notice.h"
#include "server-companions.h"
#include "server-skylight.h"
#include "server-visibility.h"

static const uint64_t block_addr = 0x185fdc7a4;
static const uint64_t resume_output_addr = 0x185fdc7b4;
static const uint64_t reply_addr = 0x185fdc824;
static const uint64_t session_addr = 0x185fdc7d0;

static const uint32_t block_words[] = {
	0xf9403288, 0xb40003e8, 0x3961f917, 0x7950f915
};
static const uint32_t after_words[] = {0xb9487916, 0xaa1403e0, 0x97f8b026};
static const uint32_t reply_words[] = {0x39009268, 0xb900227f};
static const uint32_t session_words[] = {
	0x903085a9, 0xf9419d29, 0xf9401129, 0xf9407129, 0xf9414929,
	0xfd404280, 0xfd407121, 0x1e612000, 0x1e614c00
};

static struct mak4_menu_visibility state;

__attribute__((used, visibility("hidden"))) uintptr_t mak4_visibility_output;
__attribute__((used, visibility("hidden"))) uintptr_t mak4_visibility_reply;

__attribute__((used, visibility("hidden"))) int
mak4_visibility_answer(uint8_t *space)
{
	return mak4_menu_visibility_answer(&state, space);
}

/* Entered by branch inside _XIsMenuBarVisibleOnSpace: x20 Space, x19 reply. */
__asm__(
    ".text\n"
    ".p2align 2\n"
    ".private_extern _mak4_visibility_stub\n"
    "_mak4_visibility_stub:\n"
    "ldr x8,[x20,#0x60]\n"
    "cbz x8,1f\n"
    "ldrb w23,[x8,#0x87e]\n"
    "ldrh w21,[x8,#0x87c]\n"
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
at(intptr_t slide, uint64_t address)
{
	return (uint32_t *)(address + slide);
}

static int
same(intptr_t slide, uint64_t address, const uint32_t *words, size_t size)
{
	return !memcmp(at(slide, address), words, size);
}

static uint32_t *
site(const char **error)
{
	intptr_t slide = mak4_skylight_slide();

	if (!slide) {
		*error = "SkyLight is not the reverse-engineered build; "
		    "menu-bar visibility left to WindowServer";
		return NULL;
	}
	if ((!mak4_server_visibility_installed() &&
	    !same(slide, block_addr, block_words, sizeof(block_words))) ||
	    !same(slide, resume_output_addr, after_words,
	    sizeof(after_words)) ||
	    !same(slide, reply_addr, reply_words, sizeof(reply_words)) ||
	    !same(slide, session_addr, session_words, sizeof(session_words))) {
		*error = "SkyLight menu-bar visibility does not match its "
		    "recovered instructions";
		return NULL;
	}
	return at(slide, block_addr);
}

struct mak4_menu_visibility *
mak4_server_visibility_state(void)
{
	return &state;
}

int
mak4_server_visibility_installed(void)
{
	intptr_t slide = mak4_skylight_slide();

	return slide && !memcmp(at(slide, block_addr), mak4_code_jump,
	    sizeof(mak4_code_jump));
}

const char *
mak4_server_visibility_install(
    void (*patch)(uint32_t *, const uint32_t *, size_t))
{
	struct mak4_companions *companions = mak4_server_companions_state();
	const char *error = NULL;
	uint32_t *target, words[4];
	intptr_t slide;
	uintptr_t stub;

	if (!(target = site(&error)))
		return error;
	if (!companions->native.stationary)
		return "Menu-bar visibility needs companion placement "
		    "installed";
	slide = mak4_skylight_slide();
	state.session = companions->session;
	state.stationary = companions->native.stationary;
	mak4_visibility_output = (uintptr_t)(resume_output_addr + slide);
	mak4_visibility_reply = (uintptr_t)(reply_addr + slide);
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
	patch(target, block_words, 4);
	return NULL;
}
