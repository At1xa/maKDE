/* Status-item state of menu Spaces whose native output is retired.
 * SkyLight UUID 995bcbdd-5656-3d16-bfa1-0ab357c2a13e. */
#include <simd/simd.h>
#include <stddef.h>
#include <stdint.h>

#include "menu-status.h"
#include "menu-status-code.h"
#include "server-menu-status.h"
#include "server-skylight.h"

static const uint64_t session_control_ref = 0x1e7090338;

static const struct mak4_skylight_routine rebuild_fn = {
	0x185cf6a30, {0xd503237f, 0x6db63bef, 0x6d0133ed, 0x6d022beb}
};
static const struct mak4_skylight_routine front_connection = {
	0x185cf8e14, {0xd503237f, 0xa9bd57f6, 0xa9014ff4, 0xa9027bfd}
};
static const struct mak4_skylight_routine app_bar_info = {
	0x185cf5e5c, {0xd503237f, 0xd10543ff, 0xa9134ff4, 0xa9147bfd}
};
static const struct mak4_skylight_routine update_status = {
	0x185cf9b94, {0xd503237f, 0xd10143ff, 0x6d0123e9, 0xa90257f6}
};
static const struct mak4_skylight_routine assign_spaces = {
	0x185e9ce40, {0xd503237f, 0xd10143ff, 0xa9034ff4, 0xa9047bfd}
};
static const struct mak4_skylight_routine color_is_dark = {
	0x185c5cbd8, {0xd503237f, 0xd10183ff, 0x6d012beb, 0x6d0223e9}
};
static const struct mak4_skylight_routine context_destructor = {
	0x185cfdd70, {0xd503237f, 0xa9be4ff4, 0xa9017bfd, 0x910043fd}
};

static struct mak4_menu_status state;
static uint32_t (*front_call)(void *, unsigned char);

static uint32_t
front(void *space)
{
	return front_call(space, 1);
}

static uint32_t *
site(void)
{
	return (uint32_t *)(rebuild_fn.address + mak4_skylight_slide());
}

struct mak4_menu_status *
mak4_server_menu_status_state(void)
{
	return &state;
}

int
mak4_server_menu_status_installed(void)
{
	return mak4_skylight_slide() && mak4_menu_status_hooked(site());
}

const char *
mak4_server_menu_status_install(
    void (*patch)(uint32_t *, const uint32_t *, size_t),
    const float background[3])
{
	const char *error = NULL;
	unsigned char (*dark)(simd_float4);
	uint32_t *target;

	if (!(dark = mak4_skylight_resolve(&color_is_dark, &error)))
		return error;
	state.appearance = dark(simd_make_float4(background[0], background[1],
	    background[2], 1)) ? 1 : 0;
	target = site();
	if (mak4_menu_status_hook_owns(target))
		return NULL;
	if (!mak4_menu_status_hooked(target) &&
	    !mak4_skylight_resolve(&rebuild_fn, &error))
		return error;
	if (!(front_call = mak4_skylight_resolve(&front_connection, &error)) ||
	    !(state.info = mak4_skylight_resolve(&app_bar_info, &error)) ||
	    !(state.update = mak4_skylight_resolve(&update_status, &error)) ||
	    !(state.assign = mak4_skylight_resolve(&assign_spaces, &error)) ||
	    !(state.destroy_context = mak4_skylight_resolve(
	    &context_destructor, &error)))
		return error;
	state.front = front;
	state.session = (void **)(session_control_ref + mak4_skylight_slide());
	state.updates = 0;
	state.contexts = 0;
	return mak4_menu_status_hook(target, rebuild_fn.words, &state, patch);
}

const char *
mak4_server_menu_status_remove(
    void (*patch)(uint32_t *, const uint32_t *, size_t))
{
	if (mak4_server_menu_status_installed())
		patch(site(), rebuild_fn.words, 4);
	return NULL;
}
