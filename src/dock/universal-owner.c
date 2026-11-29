#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <mach-o/loader.h>
#include <mach/mach.h>
#include <servers/bootstrap.h>
#include <spawn.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "../menubar/skylight-build.h"
#include "universal-owner.h"

#define ENT(s, b) { "com.apple." s, MAK4_OWNERSHIP_ENTITLED_##b }
#define COFF(f) offsetof(struct mak4_dock_ownership_contract, f)

typedef struct __SecTask *SecTaskRef;
extern char **environ;
extern SecTaskRef SecTaskCreateFromSelf(CFAllocatorRef);
extern CFTypeRef SecTaskCopyValueForEntitlement(SecTaskRef, CFStringRef,
                                                CFErrorRef *);

const uint8_t mak4_skylight_26b131_uuid[16] = { 0x1a, 0xd2, 0x6a, 0xfb,
                                                0xb3, 0x13, 0x30, 0x86,
                                                0x95, 0xf0, 0x43, 0xfc,
                                                0x18, 0xb8, 0xfb, 0xca };

static const struct {
	const char *k;
	uint32_t bit;
} ents[7] = { ENT("private.skylight.universal-owner", UNIVERSAL),
              ENT("private.skylight.windowmanager", WINDOWMANAGER),
              ENT("private.SkyLight.systemgestures", SYSTEM_GESTURES),
              ENT("private.skylight.desktop-effects", DESKTOP_EFFECTS),
              ENT("private.wallpaper", WALLPAPER),
              ENT("private.windowmanager", WM_CLIENT),
              ENT("private.dock.spaces", DOCK_SPACES) };

static int
task_ent(SecTaskRef t, const char *k)
{
	CFStringRef s;
	CFTypeRef v;
	int ok;

	if (!t || !k || !*k ||
	    !(s = CFStringCreateWithCString(NULL, k, kCFStringEncodingUTF8)))
		return 0;
	v = SecTaskCopyValueForEntitlement(t, s, NULL);
	ok = v && CFGetTypeID(v) == CFBooleanGetTypeID() &&
	     CFBooleanGetValue((CFBooleanRef)v);
	if (v)
		CFRelease(v);
	CFRelease(s);
	return ok;
}

int
mak4_dock_ownership_self_entitled(const char *k)
{
	SecTaskRef t = SecTaskCreateFromSelf(NULL);
	int ok = task_ent(t, k);

	if (t)
		CFRelease(t);
	return ok;
}

uint32_t
mak4_dock_ownership_entitlements(void)
{
	SecTaskRef t = SecTaskCreateFromSelf(NULL);
	uint32_t m = 0;
	size_t i;

	if (!t)
		return 0;
	for (i = 0; i < 7; i++)
		if (task_ent(t, ents[i].k))
			m |= ents[i].bit;
	CFRelease(t);
	return m;
}

static int
img_uuid(const void *sym, uint8_t out[16])
{
	Dl_info di;
	const struct mach_header_64 *mh;
	const uint8_t *p, *e;
	uint32_t i;

	if (!dladdr(sym, &di) || !di.dli_fbase)
		return 0;
	mh = di.dli_fbase;
	if (mh->magic != MH_MAGIC_64)
		return 0;
	p = (const uint8_t *)(mh + 1);
	e = p + mh->sizeofcmds;
	for (i = 0; i < mh->ncmds; i++) {
		const struct load_command *lc = (const struct load_command *)p;

		if (p + sizeof(*lc) > e || lc->cmdsize < sizeof(*lc) ||
		    p + lc->cmdsize > e)
			break;
		if (lc->cmd == LC_UUID &&
		    lc->cmdsize >= sizeof(struct uuid_command)) {
			memcpy(out, ((const struct uuid_command *)p)->uuid,
			       16);
			return 1;
		}
		p += lc->cmdsize;
	}
	return 0;
}

int
mak4_dock_ownership_probe(struct mak4_dock_ownership_contract *out)
{
	static const struct {
		const char *n;
		size_t off;
	} svcs[4] = { { "com.apple.dock.server", COFF(dock_server_checkin) },
	              { "com.apple.dock.spaces", COFF(dock_spaces_checkin) },
	              { "com.apple.dock.fullscreen",
		        COFF(dock_fullscreen_checkin) },
	              { "com.apple.dock.remotedesktoppicture",
		        COFF(dock_wallpaper_checkin) } };
	static const char *const sn[4] = { "SLSMainConnectionID",
	                                   "SLSSetUniversalOwner",
	                                   "SLSSpaceCreate",
	                                   "SLSSpaceDestroy" };
	void *sl, *sym[4];
	size_t i;
	int cid;

	if (!out)
		return -1;
	*out = (struct mak4_dock_ownership_contract){
		.universal_owner_rc = kCGErrorCannotComplete,
		.amfi_plain_exit = -1,
		.amfi_entitled_exit = -1,
		.entitlements = mak4_dock_ownership_entitlements()
	};
	for (i = 0; i < 4; i++) {
		mach_port_t p = 0;
		kern_return_t rc =
			bootstrap_check_in(bootstrap_port, svcs[i].n, &p);

		*(kern_return_t *)((char *)out + svcs[i].off) = rc;
		if (!rc && p)
			mach_port_mod_refs(mach_task_self(), p,
			                   MACH_PORT_RIGHT_RECEIVE, -1);
	}
	if (!(sl = dlopen("/System/Library/PrivateFrameworks/"
	                  "SkyLight.framework/SkyLight",
	                  RTLD_LAZY | RTLD_LOCAL)))
		return 0;
	for (i = 0; i < 4; i++)
		if (!mak4_skylight_build(sym[i] = dlsym(sl, sn[i])))
			return dlclose(sl), 0;
	out->skylight_admitted = 1;
	out->skylight_uuid_valid = img_uuid(sym[0], out->skylight_uuid);
	(void)CGMainDisplayID();
	cid = ((int (*)(void))sym[0])();
	out->universal_owner_rc = ((CGError (*)(int))sym[1])(cid);
	if ((out->managed_space_id = ((
		     uint64_t (*)(int, int, CFTypeRef))sym[2])(cid, 0, NULL)))
		((CGError (*)(int, uint64_t))sym[3])(cid,
		                                     out->managed_space_id);
	dlclose(sl);
	return 0;
}

static int
write_file_or_copy(const char *src, const char *txt, const char *dst,
                   mode_t mode)
{
	uint8_t b[16384];
	const uint8_t *p;
	int in = -1, out, rc = -1;
	ssize_t n, w;
	size_t off;

	if (src && (in = open(src, O_RDONLY)) < 0)
		return -1;
	if ((out = open(dst, O_WRONLY | O_CREAT | O_TRUNC, mode)) < 0) {
		if (in >= 0)
			close(in);
		return -1;
	}
	for (;;) {
		if (txt) {
			n = (ssize_t)strlen(txt);
			p = (const uint8_t *)txt;
		} else {
			if ((n = read(in, b, sizeof(b))) <= 0) {
				rc = n ? -1 : 0;
				break;
			}
			p = b;
		}
		for (off = 0; off < (size_t)n;)
			if ((w = write(out, p + off, (size_t)n - off)) >= 0)
				off += (size_t)w;
			else if (errno != EINTR)
				goto out;
		if (txt) {
			rc = 0;
			break;
		}
	}
out:
	if (close(out))
		rc = -1;
	if (in >= 0)
		close(in);
	return rc;
}

static int
run_cmd(const char *const av[], int *sig, int *code)
{
	posix_spawn_file_actions_t fa;
	pid_t pid = -1;
	int st = 0, rc, fd;

	if (posix_spawn_file_actions_init(&fa))
		return -1;
	for (fd = 0; fd < 3; fd++)
		posix_spawn_file_actions_addopen(&fa, fd, "/dev/null",
		                                 fd ? O_WRONLY : O_RDONLY, 0);
	rc = posix_spawn(&pid, av[0], &fa, NULL, (char *const *)av, environ);
	posix_spawn_file_actions_destroy(&fa);
	if (rc)
		return -1;
	while (waitpid(pid, &st, 0) < 0)
		if (errno != EINTR)
			return -1;
	*sig = WIFSIGNALED(st) ? WTERMSIG(st) : 0;
	*code = WIFEXITED(st) ? WEXITSTATUS(st) : -1;
	return 0;
}

static int
sign_run(const char *bin, const char *pl, int *sig, int *code)
{
	const char *plain[] = {
		"/usr/bin/codesign", "--force", "--sign", "-", bin, NULL
	};
	const char *ent[] = { "/usr/bin/codesign", "--force", "--sign", "-",
	                      "--entitlements",    pl,        bin,      NULL };
	const char *av[] = { bin, "--amfi-noop", NULL };
	int s = 0, c = -1;

	return run_cmd(pl ? ent : plain, &s, &c) || s || c ?
	               -1 :
	               run_cmd(av, sig, code);
}

int
mak4_dock_ownership_amfi_probe(const char *helper, int *p_exit, int *e_sig,
                               int *e_exit)
{
	static const char xml[] =
		"<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
		"<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\"\n"
		" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
		"<plist version=\"1.0\"><dict>"
		"<key>com.apple.private.skylight.universal-owner</key>"
		"<true/></dict></plist>\n";
	char dir[] = "/tmp/mak4-amfi-XXXXXX", pl[64], en[64], xp[64];
	int rc = -1, s = 0, c = -1;

	if (!helper || !*helper || !p_exit || !e_sig || !e_exit)
		return -1;
	*p_exit = *e_exit = -1;
	*e_sig = 0;
	if (!mkdtemp(dir))
		return -1;
	snprintf(pl, sizeof(pl), "%s/plain", dir);
	snprintf(en, sizeof(en), "%s/entitled", dir);
	snprintf(xp, sizeof(xp), "%s/ent.plist", dir);
	if (write_file_or_copy(helper, NULL, pl, 0700) ||
	    write_file_or_copy(helper, NULL, en, 0700) ||
	    write_file_or_copy(NULL, xml, xp, 0600) ||
	    sign_run(pl, NULL, &s, &c) || s)
		goto out;
	*p_exit = c;
	if (!sign_run(en, xp, &s, &c)) {
		*e_sig = s;
		*e_exit = s ? -1 : c;
		rc = 0;
	}
out:
	unlink(pl);
	unlink(en);
	unlink(xp);
	rmdir(dir);
	return rc;
}

int
mak4_dock_ownership_transferable(const struct mak4_dock_ownership_contract *c)
{
	static const uint32_t req = MAK4_OWNERSHIP_ENTITLED_UNIVERSAL |
	                            MAK4_OWNERSHIP_ENTITLED_SYSTEM_GESTURES |
	                            MAK4_OWNERSHIP_ENTITLED_WALLPAPER |
	                            MAK4_OWNERSHIP_ENTITLED_WM_CLIENT;

	return c && c->skylight_admitted && (c->entitlements & req) == req &&
	       !c->universal_owner_rc && c->managed_space_id &&
	       !c->dock_server_checkin && !c->dock_spaces_checkin &&
	       !c->dock_fullscreen_checkin && !c->dock_wallpaper_checkin &&
	       (!c->amfi_checked ||
	        (!c->amfi_plain_exit && !c->amfi_entitled_signal &&
	         !c->amfi_entitled_exit));
}

void
mak4_dock_ownership_format_uuid(const uint8_t u[16], char out[37])
{
	if (!out)
		return;
	if (!u) {
		out[0] = '\0';
		return;
	}
	snprintf(out, 37,
	         "%02X%02X%02X%02X-%02X%02X-%02X%02X-%02X%02X-"
	         "%02X%02X%02X%02X%02X%02X",
	         u[0], u[1], u[2], u[3], u[4], u[5], u[6], u[7], u[8], u[9],
	         u[10], u[11], u[12], u[13], u[14], u[15]);
}
