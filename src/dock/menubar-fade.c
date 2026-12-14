#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <errno.h>
#include <limits.h>
#include <mach-o/dyld.h>
#include <mach-o/getsect.h>
#include <mach/mach.h>
#include <notify.h>
#include <pthread.h>
#include <ptrauth.h>
#include <signal.h>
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
#define RNT()                                                       \
        (notify_token >= 0 ?                                        \
                 (notify_cancel(notify_token), notify_token = -1) : \
                 0)
typedef void (*set_override_fn)(void *, uint64_t, float);
typedef void (*clear_overrides_fn)(void *);
typedef void (*set_alpha_fn)(void *, uint32_t, float);
typedef int (*main_conn_fn)(void);
typedef void *(*tx_create_fn)(int);
typedef int (*tx_commit_fn)(void *, int);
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
static main_conn_fn main_conn;
static tx_create_fn tx_create;
static tx_commit_fn tx_commit;
static mak4_menubar_fade_observer ov_obs;
static struct went wins[256], faded[256];
static size_t wcnt, fcnt;
static int notify_token = -1, status_enabled, ov_act, st_faded,
	   overview_token = -1;
static unsigned long fades, clears, applied;
static float lalpha = 1, malpha = 1;
static char ierr[128];
static int
other_owner_alive(void)
{
	const char *img = _dyld_get_image_name(0), *sl;
	char p[PATH_MAX], buf[256];
	FILE *f;
	int pid = 0, a = 0;
	if (!img || !(sl = strrchr(img, '/')) || strcmp(sl + 1, "Dock"))
		return 0;
	if (!mak4_fade_channel_path(p, sizeof(p), "panel-fade.status") ||
	    !(f = fopen(p, "r")))
		return 0;
	if (!fgets(buf, (int)sizeof(buf), f))
		buf[0] = 0;
	fclose(f);
	return sscanf(buf, "pid=%d active=%d", &pid, &a) == 2 && a == 1 &&
	       pid > 1 && pid != (int)getpid() &&
	       (!kill((pid_t)pid, 0) || errno == EPERM);
}
static void
write_st(void)
{
	struct mak4_menubar_fade_stats s;
	char ln[256];
	if (!status_enabled)
		return;
	mak4_menubar_fade_stats(&s);
	if (!s.fades && !s.clears && other_owner_alive())
		return;
	snprintf(ln, 256,
	         "pid=%d active=%d fades=%lu clears=%lu applied=%lu "
	         "alpha=%.4f minAlpha=%.4f windows=%zu error=%s\n",
	         (int)getpid(), s.active, s.fades, s.clears, s.applied,
	         s.last_alpha, s.min_alpha, s.windows, ierr);
	mak4_fade_channel_write_status(ln);
}
static int
wins_has(const struct went *w, size_t cnt, uint32_t id, uint64_t sp)
{
	size_t i;
	for (i = 0; i < cnt; i++)
		if (w[i].id == id && w[i].space == sp)
			return 1;
	return 0;
}
static int
ids_has(const uint32_t *ids, size_t n, uint32_t id)
{
	size_t i;
	for (i = 0; i < n; i++)
		if (ids[i] == id)
			return 1;
	return 0;
}
static void
faded_put(uint32_t id, uint64_t sp)
{
	size_t i;
	for (i = 0; i < fcnt; i++)
		if (faded[i].id == id) {
			faded[i].space = sp;
			return;
		}
	if (fcnt < 256)
		faded[fcnt++] = (struct went){ id, sp };
}
static void
faded_del(size_t idx)
{
	if (idx >= fcnt)
		return;
	if (idx + 1 < fcnt)
		memmove(&faded[idx], &faded[idx + 1],
		        (fcnt - idx - 1) * sizeof(*faded));
	fcnt--;
}
static void
restore_ids(const uint32_t *ids, size_t n)
{
	void *tx;
	int cid;
	size_t i;
	if (!n || !set_system_alpha || !main_conn || !tx_create || !tx_commit)
		return;
	if (!(cid = main_conn()) || !(tx = tx_create(cid)))
		return;
	for (i = 0; i < n; i++)
		set_system_alpha(tx, ids[i], 1.0f);
	tx_commit(tx, 0);
	CFRelease(tx);
}
static void
register_windows_bytes(const char *p, size_t len)
{
	struct went pr[256];
	uint32_t drop[256];
	const char *end = p ? p + len : 0;
	char *nx;
	unsigned long long id, sp;
	size_t n = 0, i, ndrop = 0;
	while (p && end && n < 256 && p < end) {
		if (id = strtoull(p, &nx, 10), nx == p || nx > end)
			break;
		if (p = nx, sp = strtoull(p, &nx, 10), nx == p || nx > end)
			break;
		if (p = nx, id && sp)
			pr[n++] = (struct went){ (uint32_t)id, (uint64_t)sp };
	}
	if (pthread_mutex_lock(&slk), n)
		memcpy(wins, pr, n * sizeof(*pr));
	wcnt = n;
	if (!ov_act) {
		for (i = 0; i < fcnt;)
			if (!wins_has(pr, n, faded[i].id, faded[i].space)) {
				drop[ndrop++] = faded[i].id;
				faded_del(i);
			} else
				i++;
	}
	pthread_mutex_unlock(&slk);
	restore_ids(drop, ndrop);
}
static void
read_wfile(void)
{
	char buf[8192];
	size_t len = 0;
	if (mak4_fade_channel_read(buf, sizeof(buf), &len)) {
		register_windows_bytes(buf, len);
		write_st();
	}
}
static int
listen_notify(void)
{
	char nm[128];
	mak4_fade_channel_name(nm, 128);
	if (notify_register_dispatch(
		    nm, &notify_token, dispatch_get_main_queue(), ^(int tok) {
		      (void)tok, dispatch_group_enter(mak4_calls()),
			      read_wfile(), dispatch_group_leave(mak4_calls());
		    })) {
		notify_token = -1;
		snprintf(ierr, 128, "Cannot watch panel fade notifications");
		return 0;
	}
	return 1;
}
static void
pub_ov(int act)
{
	char nm[128];
	uint64_t v = ((uint64_t)(uint32_t)getpid() << 32) | !!act;
	if (overview_token >= 0 && !notify_set_state(overview_token, v)) {
		snprintf(nm, 128, MAK4_FADE_OVERVIEW_NAME, getuid());
		notify_post(nm);
	}
}
static void
apply_fade(void *tx, uint64_t sp, float al, int clr)
{
	uint32_t ids[512];
	size_t i, n = 0;
	int want = !clr && al < 0.99f, chg, pub_st;
	float out_al = want ? al : 1.0f;
	mak4_menubar_fade_observer obs;
	pthread_mutex_lock(&slk), clr ? clears++ : fades++;
	chg = want != ov_act;
	ov_act = want;
	obs = ov_obs;
	for (i = 0; i < wcnt; i++)
		if (!sp || !wins[i].space || wins[i].space == sp) {
			ids[n++] = wins[i].id;
			if (want)
				faded_put(wins[i].id, wins[i].space);
		}
	if (!want) {
		for (i = 0; i < fcnt;)
			if (!sp || !faded[i].space || faded[i].space == sp ||
			    ((clr || !ov_act) &&
			     !wins_has(wins, wcnt, faded[i].id,
			               faded[i].space))) {
				if (n < 512 && !ids_has(ids, n, faded[i].id))
					ids[n++] = faded[i].id;
				faded_del(i);
			} else
				i++;
	}
	if (n) {
		if (!clr && (applied += n, al < malpha))
			malpha = al;
		lalpha = out_al;
	}
	pub_st = chg || clr || (want && n && !st_faded) ||
	         (!want && st_faded && (n || !fcnt));
	if (want && n)
		st_faded = 1;
	else if (!want && (clr || n || !fcnt))
		st_faded = 0;
	pthread_mutex_unlock(&slk);
	for (i = 0; i < n; i++)
		set_system_alpha(tx, ids[i], out_al);
	if (chg) {
		if (pub_ov(want), obs)
			obs(want);
	}
	if (status_enabled && pub_st)
		dispatch_group_enter(mak4_calls()),
			dispatch_async(dispatch_get_main_queue(), ^{
			  write_st(), dispatch_group_leave(mak4_calls());
			});
}
static void
wrapped_set(void *tx, uint64_t sp, float al)
{
	dispatch_group_enter(mak4_calls());
	original_set(tx, sp, al);
	apply_fade(tx, sp, al < 0 ? 1 : (al > 1 ? 1 : al), al < 0);
	dispatch_group_leave(mak4_calls());
}
static void
wrapped_clear(void *tx)
{
	dispatch_group_enter(mak4_calls());
	original_clear(tx);
	apply_fade(tx, 0, 1, 1);
	dispatch_group_leave(mak4_calls());
}
static int
rep_slot(struct slot *s, void *tgt, void *rep)
{
	kern_return_t rc;
	if (!(s->addr = import_page_find_slot(tgt))) {
		snprintf(ierr, 128, "Cannot find fade import slot");
		return 0;
	}
	if ((rc = import_page_redirect(s->addr, rep, &s->saved))) {
		s->addr = s->saved = 0;
		snprintf(ierr, 128, "Cannot write import page: %d", rc);
		return 0;
	}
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
		main_conn = (main_conn_fn)dlsym(RTLD_DEFAULT,
		                                "SLSMainConnectionID");
		tx_create = (tx_create_fn)dlsym(RTLD_DEFAULT,
		                                "SLSTransactionCreate");
		tx_commit = (tx_commit_fn)dlsym(RTLD_DEFAULT,
		                                "SLSTransactionCommit");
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
	if (ok) {
		struct mak4_menubar_fade_stats s;
		mak4_menubar_fade_stats(&s);
		if (s.fades || s.clears || !other_owner_alive())
			pub_ov(ov_act);
	}
	write_st();
	return ok;
}
void
mak4_menubar_fade_set_observer(mak4_menubar_fade_observer obs)
{
	pthread_mutex_lock(&slk);
	ov_obs = obs;
	pthread_mutex_unlock(&slk);
}
void
mak4_menubar_fade_restore(void)
{
	uint32_t rem[256];
	size_t i, nrem = 0;
	int had = status_enabled, defer = other_owner_alive();
	pthread_mutex_lock(&slk);
	for (i = 0; i < fcnt; i++)
		rem[nrem++] = faded[i].id;
	fcnt = 0;
	pthread_mutex_unlock(&slk);
	restore_ids(rem, nrem);
	if (overview_token >= 0) {
		if (!defer)
			pub_ov(0);
		notify_cancel(overview_token);
		overview_token = -1;
	}
	if (s_slot.addr)
		import_page_write(s_slot.addr, s_slot.saved);
	if (c_slot.addr)
		import_page_write(c_slot.addr, c_slot.saved);
	s_slot = c_slot = (struct slot){ 0, 0 }, RNT(),
	pthread_mutex_lock(&slk);
	wcnt = 0;
	fcnt = 0;
	ov_act = 0;
	st_faded = 0;
	fades = clears = applied = 0;
	lalpha = malpha = 1;
	pthread_mutex_unlock(&slk);
	if (had && !defer)
		write_st();
	status_enabled = 0;
}
void
mak4_menubar_fade_stats(struct mak4_menubar_fade_stats *o)
{
	pthread_mutex_lock(&slk);
	*o = (struct mak4_menubar_fade_stats){ mak4_menubar_fade_active(),
	                                       fades,
	                                       clears,
	                                       applied,
	                                       lalpha,
	                                       malpha,
	                                       wcnt };
	pthread_mutex_unlock(&slk);
}
