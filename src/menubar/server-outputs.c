/* WindowServer menu-bar output gate, report, trace and tracking inspection.
 * Matched dynamically against the loaded SkyLight image (macOS 27.2.1 / 26B131). */
#include <CoreGraphics/CoreGraphics.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "arm64-match.h"
#include "code-page.h"
#include "companion-trace.h"
#include "companions.h"
#include "menu-context.h"
#include "menu-output.h"
#include "menu-status.h"
#include "menu-visibility.h"
#include "reveal-notice.h"
#include "server-companions.h"
#include "server-menu-status.h"
#include "server-outputs.h"
#include "server-skylight.h"
#include "server-visibility.h"

static char patch_message[128];
static char retire_message[128];

void
mak4_server_patch_clear(void)
{
	patch_message[0] = '\0';
}

const char *
mak4_server_patch_error(void)
{
	return patch_message[0] ? patch_message : NULL;
}

void
mak4_server_patch(uint32_t *target, const uint32_t *words, size_t count)
{
	const char *error;
	int code = 0;

	if (patch_message[0])
		return;
	if ((error = mak4_code_page_patch(target, words, count, &code))) {
		if (code)
			snprintf(patch_message, sizeof(patch_message),
			    "%s: %d", error, code);
		else
			snprintf(patch_message, sizeof(patch_message),
			    "%s", error);
	}
}

uint32_t *
mak4_server_outputs_site(const char **error)
{
	/* PKGManagedMenuSpaceSetNeedsMenuBarRebuildType:
	 *   ldr  x8, [x24, #imm]
	 *   ldr  x8, [x8, #0x20]
	 *   ldr  x8, [x8, #0x90]
	 *   ldrb w8, [x8, #0x180]   (or mov w8, #1 when retired)
	 *   tbz  w8, #0, +0xc
	 *   mov  x22, #0
	 *   b    #imm               (join storing x22 at Space+0x58)
	 */
	static const uint32_t words[] = {
		0xf9400308u, 0xf9401108u, 0xf9404908u, 0x00000000u,
		0x36000068u, 0xd2800016u, 0x14000000u
	};
	static const uint32_t masks[] = {
		0xffc003ffu, 0xffffffffu, 0xffffffffu, 0x00000000u,
		0xffffffffu, 0xffffffffu, 0xfc000000u
	};
	const uint32_t *text, *match;
	size_t count;

	if (!mak4_skylight_text(&text, &count)) {
		if (error)
			*error = "SkyLight image is not admitted; "
			    "menu-bar outputs left to WindowServer";
		return NULL;
	}
	match = mak4_arm64_find_unique(text, count, words, masks, 7);
	if (!match || (match[3] != MAK4_OUTPUT_NATIVE &&
	    match[3] != MAK4_OUTPUT_RETIRED)) {
		if (error)
			*error = "SkyLight output decision does not match "
			    "its recovered instructions";
		return NULL;
	}
	return (uint32_t *)(match + 3);
}

int
mak4_server_outputs_gated(const char **error)
{
	uint32_t *target = mak4_server_outputs_site(error);

	if (!target)
		return -1;
	return *target == MAK4_OUTPUT_RETIRED;
}

const char *
mak4_server_outputs_write(uint32_t word)
{
	const char *error = NULL;
	uint32_t *target = mak4_server_outputs_site(&error);

	if (!target)
		return error;
	mak4_server_patch_clear();
	mak4_server_patch(target, &word, 1);
	return mak4_server_patch_error();
}

static const char *
source_gate_write(int retired)
{
	/* On 26B131, MAK4_OUTPUT_RETIRED in
	 * PKGManagedMenuSpaceSetNeedsMenuBarRebuildType prevents native
	 * menu-bar output creation; setMenuBars(_:transaction:) does not
	 * re-create outputs when retired. */
	(void)retired;
	return NULL;
}

static uint32_t *
capture_guard_site(const char **error)
{
	/* __WSCaptureMenuResolveDesktopChanges_block_invoke prologue (26B131):
	 * reads Space+0x58 and calls CGXWindow::dominant_display_id() without a
	 * NULL check.  Patching entry pacibsp -> ret skips desktop capture
	 * while native menu-bar outputs are retired. */
	enum {
		CAPTURE_NATIVE = 0xd503237fu,  /* pacibsp */
		CAPTURE_RETIRED = 0xd65f03c0u  /* ret */
	};
	static const uint32_t words[] = {
		0x00000000u, 0x6db63befu, 0x6d0133edu, 0x6d022bebu,
		0x6d0323e9u, 0xa9046ffcu, 0xa90567fau, 0xa9065ff8u,
		0xa90757f6u, 0xa9084ff4u, 0xa9097bfdu, 0x910243fdu,
		0xd110c3ffu, 0x90000008u, 0xf9400108u, 0xf9400108u,
		0xf81583a8u, 0xb4000001u, 0xaa0103f4u, 0xf9406435u,
		0xb4000015u
	};
	static const uint32_t masks[] = {
		0x00000000u, 0xffffffffu, 0xffffffffu, 0xffffffffu,
		0xffffffffu, 0xffffffffu, 0xffffffffu, 0xffffffffu,
		0xffffffffu, 0xffffffffu, 0xffffffffu, 0xffffffffu,
		0xffffffffu, 0x9f00001fu, 0xffc003ffu, 0xffffffffu,
		0xffffffffu, 0xff00001fu, 0xffffffffu, 0xffffffffu,
		0xff00001fu
	};
	const uint32_t *text, *match;
	size_t count;

	if (!mak4_skylight_text(&text, &count)) {
		if (error)
			*error = "SkyLight image is not admitted";
		return NULL;
	}
	match = mak4_arm64_find_unique(text, count, words, masks, 21);
	if (!match || (match[0] != CAPTURE_NATIVE &&
	    match[0] != CAPTURE_RETIRED)) {
		if (error)
			*error = "SkyLight menu capture block does not match "
			    "its recovered instructions";
		return NULL;
	}
	return (uint32_t *)match;
}

static const char *
capture_guard_write(int retired)
{
	const char *error = NULL;
	uint32_t *target = capture_guard_site(&error);
	uint32_t word = retired ? 0xd65f03c0u : 0xd503237fu;

	if (!target)
		return error;
	mak4_server_patch_clear();
	mak4_server_patch(target, &word, 1);
	return mak4_server_patch_error();
}

static const char *
resolve_walk(void (**walk)(void (^)(void *)))
{
	static const uint32_t words[] = {
		0xd503237fu, 0xd10303ffu, 0x6d0823e9u, 0xa90957f6u,
		0xa90a4ff4u, 0xa90b7bfdu, 0x9102c3fdu, 0xaa0003f4u
	};
	const uint32_t *text, *match;
	size_t count;

	if (!mak4_skylight_text(&text, &count))
		return "SkyLight image is not admitted";
	match = mak4_arm64_find_unique(text, count, words, NULL, 8);
	if (!match)
		return "SkyLight managed-menu-Space iterator not uniquely "
		    "matched";
	*walk = mak4_skylight_sign_fn(match);
	return NULL;
}

static const char *
rebuild_all(void)
{
	/* PKGManagedMenuSpaceSetNeedsMenuBarRebuildType prologue (26B131). */
	static const uint32_t set_words[] = {
		0xd503237fu, 0x6db923e9u, 0xa9016ffcu, 0xa90267fau,
		0xa9035ff8u, 0xa90457f6u, 0xa9054ff4u, 0xa9067bfdu,
		0x910183fdu, 0xd10683ffu
	};
	/* PKGRebuildMenuBarsIfNeeded entry (26B131). */
	static const uint32_t reb_words[] = {
		0x90000008u, 0xf9400108u, 0xb40000a8u, 0xf9401108u,
		0xb4000068u, 0xf9406d02u, 0x14000002u, 0xd2800002u,
		0x394e0048u, 0x7100051fu, 0x54000281u, 0xd503237fu,
		0xa9bf7bfdu, 0x910003fdu, 0x390e005fu
	};
	static const uint32_t reb_masks[] = {
		0x9f00001fu, 0xffc003ffu, 0xffffffffu, 0xffffffffu,
		0xffffffffu, 0xffffffffu, 0xffffffffu, 0xffffffffu,
		0xffffffffu, 0xffffffffu, 0xffffffffu, 0xffffffffu,
		0xffffffffu, 0xffffffffu, 0xffffffffu
	};
	uint32_t *site;
	void (*walk)(void (^)(void *));
	void (*set_needs)(void *, uint64_t);
	void (*rebuild)(void);
	const uint32_t *text, *set_match = NULL, *reb_match;
	const char *error = NULL;
	size_t count, k;

	if ((error = resolve_walk(&walk)))
		return error;
	if (!(site = mak4_server_outputs_site(&error)))
		return error;
	if (!mak4_skylight_text(&text, &count))
		return "SkyLight image is not admitted";
	for (k = 10; k < 256 && site - k >= text; k++) {
		if (memcmp(site - k, set_words, sizeof(set_words)) == 0) {
			set_match = site - k;
			break;
		}
	}
	if (!set_match)
		return "SkyLight menu-bar rebuild preparer prologue not found";
	reb_match = mak4_arm64_find_unique(text, count, reb_words, reb_masks,
	    15);
	if (!reb_match)
		return "SkyLight menu-bar rebuild entry not uniquely matched";
	set_needs = mak4_skylight_sign_fn(set_match);
	rebuild = mak4_skylight_sign_fn(reb_match);
	/* Bit 11 (0x800) enters the output decision gate, bit 1 (0x2) forces
	 * preparation even when already pending, bit 0 (0x1) schedules. */
	walk(^(void *space) {
		if (space)
			set_needs(space, 0x803u);
	});
	rebuild();
	return NULL;
}

static const char *
count_spaces(unsigned *outputs, unsigned *contexts)
{
	void (*walk)(void (^)(void *));
	const char *error;

	if ((error = resolve_walk(&walk)))
		return error;
	if (outputs)
		*outputs = mak4_menu_output_count(walk);
	if (contexts)
		*contexts = mak4_menu_context_count(walk);
	return NULL;
}

const char *
mak4_server_outputs_report(FILE *out)
{
	struct mak4_companions *companions = mak4_server_companions_state();
	struct mak4_reveal_notices *reveals = mak4_server_companions_reveals();
	struct mak4_menu_status *status = mak4_server_menu_status_state();
	struct mak4_menu_visibility *vis = mak4_server_visibility_state();
	const char *error = NULL;
	unsigned outputs = 0, contexts = 0;
	int gated;

	if ((gated = mak4_server_outputs_gated(&error)) < 0)
		return error;
	if ((error = count_spaces(&outputs, &contexts)))
		return error;
	fprintf(out, "Native menu contexts: %u remaining, %u released.\n",
	    contexts, status->contexts);
	fprintf(out, "PASS: native menu-bar outputs %s; %u output(s) on menu "
	    "Spaces; companions placed by ",
	    gated ? "retired" : "produced", outputs);
	if (mak4_server_companions_installed())
		fprintf(out, "mak4 (%u entries, %u without a Space, %u "
		    "placements, %u windows, bar %d pt, %lu reveal wake-ups, "
		    "%lu refused)",
		    mak4_server_companions_entries(),
		    mak4_server_companions_null_spaces(),
		    companions->placements, companions->moves,
		    (int)companions->bar_height, reveals->posts,
		    reveals->failures);
	else
		fputs("Apple", out);
	fprintf(out, "; status state of %u retired Space rebuild(s) updated "
	    "(%s); visibility answered by ",
	    status->updates, status->appearance ? "dark" : "light");
	if (mak4_server_visibility_installed())
		fprintf(out, "mak4 (%u answers, %u visible)",
		    vis->answers, vis->visible);
	else
		fputs("Apple", out);
	fputs(".\n", out);
	return NULL;
}

const char *
mak4_server_outputs_retire(const float background[3], double bar, FILE *out)
{
	const char *error;
	unsigned left = 0;

	mak4_server_patch_clear();
	if ((error = mak4_server_companions_install(mak4_server_patch, bar)) ||
	    (error = mak4_server_patch_error()))
		return error;
	if ((error = mak4_server_visibility_install(mak4_server_patch)) ||
	    (error = mak4_server_patch_error())) {
		mak4_server_patch_clear();
		mak4_server_companions_remove(mak4_server_patch);
		return error;
	}
	if ((error = mak4_server_menu_status_install(mak4_server_patch,
	    background)) || (error = mak4_server_patch_error())) {
		mak4_server_patch_clear();
		mak4_server_visibility_remove(mak4_server_patch);
		mak4_server_companions_remove(mak4_server_patch);
		return error;
	}
	if ((error = source_gate_write(1))) {
		mak4_server_patch_clear();
		mak4_server_menu_status_remove(mak4_server_patch);
		mak4_server_visibility_remove(mak4_server_patch);
		mak4_server_companions_remove(mak4_server_patch);
		return error;
	}
	if ((error = capture_guard_write(1))) {
		source_gate_write(0);
		mak4_server_patch_clear();
		mak4_server_menu_status_remove(mak4_server_patch);
		mak4_server_visibility_remove(mak4_server_patch);
		mak4_server_companions_remove(mak4_server_patch);
		return error;
	}
	if ((error = mak4_server_outputs_write(MAK4_OUTPUT_RETIRED))) {
		capture_guard_write(0);
		source_gate_write(0);
		mak4_server_patch_clear();
		mak4_server_menu_status_remove(mak4_server_patch);
		mak4_server_visibility_remove(mak4_server_patch);
		mak4_server_companions_remove(mak4_server_patch);
		return error;
	}
	if ((error = rebuild_all()) || (error = count_spaces(&left, NULL))) {
		mak4_server_outputs_write(MAK4_OUTPUT_NATIVE);
		source_gate_write(0);
		rebuild_all();
		capture_guard_write(0);
		mak4_server_patch_clear();
		mak4_server_menu_status_remove(mak4_server_patch);
		mak4_server_visibility_remove(mak4_server_patch);
		mak4_server_companions_remove(mak4_server_patch);
		return error;
	}
	if (left) {
		mak4_server_outputs_write(MAK4_OUTPUT_NATIVE);
		source_gate_write(0);
		rebuild_all();
		capture_guard_write(0);
		mak4_server_patch_clear();
		mak4_server_menu_status_remove(mak4_server_patch);
		mak4_server_visibility_remove(mak4_server_patch);
		mak4_server_companions_remove(mak4_server_patch);
		snprintf(retire_message, sizeof(retire_message),
		    "%u native menu-bar output(s) remained; production "
		    "restored", left);
		return retire_message;
	}
	return mak4_server_outputs_report(out);
}

const char *
mak4_server_outputs_restore(FILE *out)
{
	const char *error = NULL;
	int gated;

	if ((gated = mak4_server_outputs_gated(&error)) < 0)
		return error;
	if (gated) {
		if ((error = source_gate_write(0)))
			return error;
		if ((error = mak4_server_outputs_write(MAK4_OUTPUT_NATIVE)))
			return error;
		if ((error = rebuild_all()))
			return error;
	}
	if ((error = capture_guard_write(0)))
		return error;
	mak4_server_patch_clear();
	if ((error = mak4_server_menu_status_remove(mak4_server_patch)) ||
	    (error = mak4_server_patch_error()))
		return error;
	if ((error = mak4_server_visibility_remove(mak4_server_patch)) ||
	    (error = mak4_server_patch_error()))
		return error;
	if ((error = mak4_server_companions_remove(mak4_server_patch)) ||
	    (error = mak4_server_patch_error()))
		return error;
	return mak4_server_outputs_report(out);
}

const char *
mak4_server_outputs_trace(FILE *out)
{
	struct mak4_companion_trace *trace;
	void (*walk)(void (^)(void *));
	const char *error;
	unsigned i;

	if ((error = mak4_server_outputs_report(out)))
		return error;
	if ((error = resolve_walk(&walk)))
		return error;
	walk(^(void *space) {
		unsigned char *bytes = space;
		void *context, *output;
		uint32_t type, appearance;

		if (!bytes)
			return;
		memcpy(&context, bytes + 0xc8, sizeof(context));
		memcpy(&output, bytes + 0x58, sizeof(output));
		memcpy(&type, bytes + 8, sizeof(type));
		memcpy(&appearance, bytes + 0xa4, sizeof(appearance));
		fprintf(out, "space %p type %u appearance %u context %s "
		    "output %s\n", space, type, appearance,
		    context ? "yes" : "no", output ? "yes" : "no");
	});
	trace = &mak4_server_companions_state()->trace;
	for (i = 0; i < trace->count; i++)
		fprintf(out, "%s\n", trace->lines[i]);
	fprintf(out, "(%u trace lines; drained)\n", trace->count);
	mak4_companion_trace_clear(trace);
	return NULL;
}

const char *
mak4_server_tracking_report(FILE *out)
{
	static const uint32_t trk_words[] = {
		0xd503237fu, 0x6dbc2bebu, 0x6d0123e9u, 0xa9024ff4u,
		0xa9037bfdu, 0x9100c3fdu, 0x4ea31c68u, 0x4ea21c49u,
		0x4ea11c2au, 0x4ea01c0bu, 0x94000000u, 0xaa0003f3u,
		0x94000000u, 0x94000000u, 0x90000008u, 0x91000108u,
		0x6d00290bu, 0x6d012109u
	};
	static const uint32_t trk_masks[] = {
		0xffffffffu, 0xffffffffu, 0xffffffffu, 0xffffffffu,
		0xffffffffu, 0xffffffffu, 0xffffffffu, 0xffffffffu,
		0xffffffffu, 0xffffffffu, 0xfc000000u, 0xffffffffu,
		0xfc000000u, 0xfc000000u, 0x9f00001fu, 0xff8003ffu,
		0xffffffffu, 0xffffffffu
	};
	const uint32_t *text, *writer, *lock_helper;
	size_t count, k;
	uintptr_t rect_addr, guard_addr = 0;
	CGRect rect;
	uint8_t guard;

	if (!mak4_skylight_text(&text, &count))
		return "SkyLight image is not admitted; "
		    "tracking rect unavailable";
	writer = mak4_arm64_find_unique(text, count, trk_words, trk_masks, 18);
	if (!writer)
		return "SkyLight tracking writer not uniquely matched";
	rect_addr = mak4_arm64_adrp_add(writer + 14);
	lock_helper = mak4_arm64_branch_target(writer + 10);
	for (k = 0; lock_helper && k < 16; k++) {
		if ((guard_addr = mak4_arm64_adrp_add(lock_helper + k)))
			break;
	}
	if (!rect_addr || !guard_addr)
		return "SkyLight tracking rect or guard could not be decoded";
	memcpy(&rect, (const void *)rect_addr, sizeof(rect));
	guard = *(const uint8_t *)guard_addr;
	fprintf(out, "PASS: menu-bar tracking rect guard=%d "
	    "rect={%g,%g,%g,%g}.\n", (int)guard, rect.origin.x, rect.origin.y,
	    rect.size.width, rect.size.height);
	return NULL;
}
