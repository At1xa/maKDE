#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <mach-o/getsect.h>
#include <mach/mach.h>
#include <notify.h>
#include <pthread.h>
#include <ptrauth.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "../inject/calls.h"
#include "fade-channel.h"
#include "import-page.h"
#include "menubar-fade.h"
#define MLK pthread_mutex_lock(&slk)
#define MUL pthread_mutex_unlock(&slk)
#define GE() dispatch_group_enter(mak4_calls())
#define GL() dispatch_group_leave(mak4_calls())
#define MQ dispatch_get_main_queue()
#define RNT()                                                       \
        (notify_token >= 0 ?                                        \
                 (notify_cancel(notify_token), notify_token = -1) : \
                 0)
typedef void (*set_override_fn)(void *, uint64_t, float);
typedef void (*clear_overrides_fn)(void *);
typedef void (*set_alpha_fn)(void *, uint32_t, float);
struct slot {
	void **addr, *saved;
};
struct went {
	uint32_t id;
	uint64_t space;
};
static pthread_mutex_t slk = PTHREAD_MUTEX_INITIALIZER;
static struct slot s_slot, c_slot;
static set_override_fn original_set;
static clear_overrides_fn original_clear;
static set_alpha_fn set_system_alpha;
static mak4_menubar_fade_observer ov_obs;
static struct went wins[256];
static size_t wcnt;
static int notify_token = -1, status_enabled, ov_act, overview_token = -1;
static unsigned long fades, clears, applied;
static float lalpha = 1, malpha = 1;
static char ierr[128];
static void
write_st(void)
{
	struct mak4_menubar_fade_stats s;
	char ln[256];
	if (!status_enabled)
		return;
	mak4_menubar_fade_stats(&s);
	snprintf(ln, 256,
	         "pid=%d active=%d fades=%lu clears=%lu applied=%lu "
	         "alpha=%.4f minAlpha=%.4f windows=%zu error=%s\n",
	         (int)getpid(), s.active, s.fades, s.clears, s.applied,
	         s.last_alpha, s.min_alpha, s.windows, ierr);
	mak4_fade_channel_write_status(ln);
}
static void
register_windows_bytes(const char *p, size_t len)
{
	struct went pr[256];
	const char *end = p ? p + len : 0;
	char *nx;
	unsigned long long id, sp;
	size_t n = 0;
	while (p && end && n < 256 && p < end) {
		if (id = strtoull(p, &nx, 10), nx == p || nx > end)
			break;
		if (p = nx, sp = strtoull(p, &nx, 10), nx == p || nx > end)
			break;
		if (p = nx, id && sp)
			pr[n++] = (struct went){ (uint32_t)id, (uint64_t)sp };
	}
	if (MLK, n)
		memcpy(wins, pr, n * sizeof(*pr));
	wcnt = n, MUL;
}
static void
read_wfile(void)
{
	char buf[8192];
	size_t len = 0;
	if (mak4_fade_channel_read(buf, sizeof(buf), &len))
		register_windows_bytes(buf, len), write_st();
}
static int
listen_notify(void)
{
	char nm[128];
	mak4_fade_channel_name(nm, 128);
	if (notify_register_dispatch(nm, &notify_token, MQ, ^(int tok) {
	      (void)tok, GE(), read_wfile(), GL();
	    }))
		return notify_token = -1,
		       snprintf(ierr, 128,
		                "Cannot watch panel fade notifications"),
		       0;
	return 1;
}
static void
pub_ov(int act)
{
	char nm[128];
	uint64_t v = ((uint64_t)(uint32_t)getpid() << 32) | !!act;
	if (overview_token >= 0 && !notify_set_state(overview_token, v))
		snprintf(nm, 128, MAK4_FADE_OVERVIEW_NAME, getuid()),
			notify_post(nm);
}
static void
apply_fade(void *tx, uint64_t sp, float al, int clr)
{
	uint32_t ids[256];
	size_t i, n = 0;
	int want = !clr && al < 0.99f, chg;
	mak4_menubar_fade_observer obs;
	MLK, clr ? clears++ : fades++;
	for (i = 0; i < wcnt; i++)
		if (!sp || !wins[i].space || wins[i].space == sp)
			ids[n++] = wins[i].id;
	if (n) {
		if (!clr && (applied += n, al < malpha))
			malpha = al;
		lalpha = al;
	}
	chg = want != ov_act, ov_act = want, obs = ov_obs, MUL;
	for (i = 0; i < n; i++)
		set_system_alpha(tx, ids[i], al);
	if (chg) {
		if (pub_ov(want), obs)
			obs(want);
		if (status_enabled)
			GE(), dispatch_async(MQ, ^{
			  write_st(), GL();
			});
	}
}
static void
wrapped_set(void *tx, uint64_t sp, float al)
{
	GE(), original_set(tx, sp, al);
	apply_fade(tx, sp, al < 0 ? 1 : (al > 1 ? 1 : al), al < 0), GL();
}
static void
wrapped_clear(void *tx)
{
	GE(), original_clear(tx), apply_fade(tx, 0, 1, 1), GL();
}
static int
rep_slot(struct slot *s, void *tgt, void *rep)
{
	kern_return_t rc;
	if (!(s->addr = import_page_find_slot(tgt)))
		return snprintf(ierr, 128, "Cannot find fade import slot"), 0;
	if ((rc = import_page_redirect(s->addr, rep, &s->saved)))
		return s->addr = s->saved = 0,
		       snprintf(ierr, 128, "Cannot write import page: %d", rc),
		       0;
	return 1;
}
int
mak4_menubar_fade_active(void)
{
	return s_slot.addr && c_slot.addr;
}
const char *
mak4_menubar_fade_error(void)
{
	return ierr;
}
int
mak4_menubar_fade_install(void)
{
	char nm[128];
	void *set, *clr;
	int ok = 0;
	if (overview_token < 0) {
		snprintf(nm, 128, MAK4_FADE_OVERVIEW_NAME, getuid());
		if (notify_register_check(nm, &overview_token))
			overview_token = -1;
	}
	if (status_enabled = 1, mak4_menubar_fade_active())
		ok = 1;
	else {
		ierr[0] = 0;
		set = dlsym(RTLD_DEFAULT,
		            "SLSTransactionSetMenuBarSystemOverrideAlpha");
		clr = dlsym(RTLD_DEFAULT,
		            "SLSTransactionClearMenuBarSystemOverrideAlphas");
		set_system_alpha = (set_alpha_fn)dlsym(
			RTLD_DEFAULT, "SLSTransactionSetWindowSystemAlpha");
		if (!set || !clr || !set_system_alpha)
			snprintf(ierr, 128, "Missing SkyLight fade symbols");
		else if (original_set = (set_override_fn)set,
		         original_clear = (clear_overrides_fn)clr,
		         listen_notify()) {
			read_wfile();
			if (!rep_slot(&s_slot, set, (void *)wrapped_set))
				RNT();
			else if (!rep_slot(&c_slot, clr,
			                   (void *)wrapped_clear))
				import_page_write(s_slot.addr, s_slot.saved),
					s_slot = (struct slot){ 0, 0 }, RNT();
			else
				ok = 1;
		}
	}
	return ok ? pub_ov(ov_act) : (void)0, write_st(), ok;
}
void
mak4_menubar_fade_set_observer(mak4_menubar_fade_observer obs)
{
	MLK, ov_obs = obs, MUL;
}
void
mak4_menubar_fade_restore(void)
{
	int had = status_enabled;
	if (overview_token >= 0)
		pub_ov(0), notify_cancel(overview_token), overview_token = -1;
	if (s_slot.addr)
		import_page_write(s_slot.addr, s_slot.saved);
	if (c_slot.addr)
		import_page_write(c_slot.addr, c_slot.saved);
	s_slot = c_slot = (struct slot){ 0, 0 }, RNT(), MLK;
	wcnt = 0, ov_act = 0, fades = clears = applied = 0;
	lalpha = malpha = 1, MUL;
	if (had)
		write_st();
	status_enabled = 0;
}
void
mak4_menubar_fade_stats(struct mak4_menubar_fade_stats *o)
{
	MLK;
	*o = (struct mak4_menubar_fade_stats){ mak4_menubar_fade_active(),
	                                       fades,
	                                       clears,
	                                       applied,
	                                       lalpha,
	                                       malpha,
	                                       wcnt };
	MUL;
}
