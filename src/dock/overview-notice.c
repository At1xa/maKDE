#include <math.h>
#include <notify.h>
#include <stdint.h>
#include <stdio.h>
#include <unistd.h>

#include "overview-notice.h"

static int token = -1, active;
static uint64_t color;

void
mak4_overview_notice_name(char *name, unsigned long size)
{
	snprintf(name, size, "user.%u.org.mak4.overview", getuid());
}

static uint64_t
component(double value)
{
	return (uint64_t)(value * 255.0 + 0.5);
}

static int
publish(int enabled, int active)
{
	char name[128];
	uint64_t state;

	if (token < 0)
		return 0;
	state = (uint64_t)(uint32_t)getpid() << 32 | color;
	if (enabled)
		state |= MAK4_OVERVIEW_ENABLED;
	if (active)
		state |= MAK4_OVERVIEW_ACTIVE;
	mak4_overview_notice_name(name, sizeof(name));
	return notify_set_state(token, state) == NOTIFY_STATUS_OK &&
	    notify_post(name) == NOTIFY_STATUS_OK;
}

int
mak4_overview_notice_install(double r, double g, double b)
{
	char name[128];

	if (!isfinite(r) || !isfinite(g) || !isfinite(b) || r < 0 || r > 1 ||
	    g < 0 || g > 1 || b < 0 || b > 1)
		return 0;
	mak4_overview_notice_name(name, sizeof(name));
	if (token < 0 &&
	    notify_register_check(name, &token) != NOTIFY_STATUS_OK) {
		token = -1;
		return 0;
	}
	color = component(r) << 16 | component(g) << 8 | component(b);
	return publish(1, active);
}

void
mak4_overview_notice_set_active(int want)
{
	active = want ? 1 : 0;
	publish(1, active);
}

void
mak4_overview_notice_remove(void)
{
	publish(0, 0);
	if (token >= 0)
		notify_cancel(token);
	token = -1;
	active = 0;
}

int
mak4_overview_notice_hooked(void)
{
	return token >= 0;
}
