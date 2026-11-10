/* WindowServer menu-bar output gate, report, trace and tracking inspection.
 * SkyLight UUID 995bcbdd-5656-3d16-bfa1-0ab357c2a13e. */
#include <CoreGraphics/CoreGraphics.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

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

static const uint64_t decision_addr = 0x185cf6b60;
static const uint64_t gate_addr = 0x185cf6b6c;
static const uint64_t source_gate_addr = 0x185d5737c;
static const uint64_t source_target_addr = 0x185d573e8;
static const uint32_t source_gate_native = 0x91001276;
static const uint32_t source_gate_retired = 0x1400001b;
static const uint32_t decision_words[] = {
	0xf9419ea8, 0xf9401108, 0xf9404908, 0x39454108,
	0x34000068, 0xd280001c, 0x140001e8
};
static const struct mak4_skylight_routine rebuild_passing = {
	0x185cf6614, {0xd503237f, 0xa9bc6ffc, 0xa90157f6, 0xa9024ff4}
};
static const struct mak4_skylight_routine for_each_space = {
	0x185df9bf4, {0xd503237f, 0xd10303ff, 0x6d0823e9, 0xa90957f6}
};
static const uint64_t tracking_rect_addr = 0x1e708e318;
static const uint64_t tracking_guard_addr = 0x1e708e338;
static const uint64_t session_control_ref = 0x1e7090338;
static const struct mak4_skylight_routine tracking_writer = {
	0x185d1e280, {0xd503237f, 0x6dbc2beb, 0x6d0123e9, 0xa9024ff4}
};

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
	intptr_t slide = mak4_skylight_slide();
	uint32_t *words, expected[7];
	size_t index = (gate_addr - decision_addr) / 4;

	if (!slide) {
		if (error)
			*error = "SkyLight is not the reverse-engineered "
			    "build; menu-bar outputs left to WindowServer";
		return NULL;
	}
	words = (uint32_t *)(decision_addr + slide);
	memcpy(expected, decision_words, sizeof(expected));
	expected[index] = words[index] == MAK4_OUTPUT_RETIRED ?
	    MAK4_OUTPUT_RETIRED : MAK4_OUTPUT_NATIVE;
	if (memcmp(words, expected, sizeof(expected))) {
		if (error)
			*error = "SkyLight output decision does not match "
			    "its recovered instructions";
		return NULL;
	}
	return words + index;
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

static uint32_t *
source_gate_site(const char **error)
{
	intptr_t slide = mak4_skylight_slide();
	uint32_t *site, *target;

	if (!slide) {
		*error = "SkyLight image is not admitted";
		return NULL;
	}
	site = (uint32_t *)(source_gate_addr + slide);
	target = (uint32_t *)(source_target_addr + slide);
	if ((site[0] != source_gate_native && site[0] != source_gate_retired) ||
	    site[1] != 0x91002277 || site[2] != 0x91003278 ||
	    target[0] != 0xf9000bff) {
		*error = "unexpected SkyLight menu-bar source decoder";
		return NULL;
	}
	return site;
}

static const char *
source_gate_write(uint32_t word)
{
	const char *error = NULL;
	uint32_t *site = source_gate_site(&error);

	if (!site)
		return error;
	if (*site == word)
		return NULL;
	mak4_server_patch_clear();
	mak4_server_patch(site, &word, 1);
	return mak4_server_patch_error();
}

static const char *
resolve_walk(void (**walk)(void (^)(void *)))
{
	const char *error = NULL;

	if (!(*walk = mak4_skylight_resolve(&for_each_space, &error)))
		return error;
	return NULL;
}

static const char *
rebuild_all(void)
{
	void (*walk)(void (^)(void *));
	void (*rebuild)(int, Mak4MenuOutputTest);
	const char *error = NULL;

	if ((error = resolve_walk(&walk)))
		return error;
	if (!(rebuild = mak4_skylight_resolve(&rebuild_passing, &error)))
		return error;
	mak4_menu_output_rebuild(walk, rebuild);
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
	if ((error = source_gate_write(source_gate_retired))) {
		mak4_server_patch_clear();
		mak4_server_menu_status_remove(mak4_server_patch);
		mak4_server_visibility_remove(mak4_server_patch);
		mak4_server_companions_remove(mak4_server_patch);
		return error;
	}
	if ((error = mak4_server_outputs_write(MAK4_OUTPUT_RETIRED))) {
		source_gate_write(source_gate_native);
		mak4_server_patch_clear();
		mak4_server_menu_status_remove(mak4_server_patch);
		mak4_server_visibility_remove(mak4_server_patch);
		mak4_server_companions_remove(mak4_server_patch);
		return error;
	}
	if ((error = rebuild_all()) || (error = count_spaces(&left, NULL))) {
		mak4_server_outputs_write(MAK4_OUTPUT_NATIVE);
		source_gate_write(source_gate_native);
		rebuild_all();
		mak4_server_patch_clear();
		mak4_server_menu_status_remove(mak4_server_patch);
		mak4_server_visibility_remove(mak4_server_patch);
		mak4_server_companions_remove(mak4_server_patch);
		return error;
	}
	if (left) {
		mak4_server_outputs_write(MAK4_OUTPUT_NATIVE);
		source_gate_write(source_gate_native);
		rebuild_all();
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
		if ((error = source_gate_write(source_gate_native)))
			return error;
		if ((error = mak4_server_outputs_write(MAK4_OUTPUT_NATIVE)))
			return error;
		if ((error = rebuild_all()))
			return error;
	} else {
		source_gate_write(source_gate_native);
	}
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
		memcpy(&output, bytes + 0x60, sizeof(output));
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
	intptr_t slide = mak4_skylight_slide();
	const char *error = NULL;
	CGRect rect;
	uint8_t guard, *ctrl, *a, *d = NULL;
	void *p190;
	double d1a8;

	if (!slide)
		return "SkyLight is not the reverse-engineered build; "
		    "tracking rect unavailable";
	if (!mak4_skylight_resolve(&tracking_writer, &error))
		return error;
	memcpy(&rect, (const void *)(tracking_rect_addr + slide),
	    sizeof(rect));
	guard = *(const uint8_t *)(tracking_guard_addr + slide);
	fprintf(out, "PASS: menu-bar tracking rect guard=%d "
	    "rect={%g,%g,%g,%g}", (int)guard, rect.origin.x, rect.origin.y,
	    rect.size.width, rect.size.height);
	ctrl = *(uint8_t **)(session_control_ref + slide);
	if (ctrl && (a = *(uint8_t **)(ctrl + 0x20)))
		d = *(uint8_t **)(a + 0xe0);
	if (d) {
		memcpy(&p190, d + 0x190, sizeof(p190));
		memcpy(&d1a8, d + 0x1a8, sizeof(d1a8));
		fprintf(out, "; managedDisplay+0x190=%p +0x198=%d "
		    "+0x1a8=%g", p190, (int)d[0x198], d1a8);
	}
	fputs(".\n", out);
	return NULL;
}
