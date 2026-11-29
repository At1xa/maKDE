#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <Security/SecTask.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <mach/mach.h>
#include <mach-o/loader.h>
#include <servers/bootstrap.h>
#include <signal.h>
#include <spawn.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "../menubar/skylight-build.h"
#include "universal-owner.h"

extern char **environ;
extern kern_return_t
bootstrap_check_in(mach_port_t bp, const name_t service_name, mach_port_t *sp);

const uint8_t mak4_skylight_26b131_uuid[16] = { 0x1a, 0xd2, 0x6a, 0xfb,
                                                0xb3, 0x13, 0x30, 0x86,
                                                0x95, 0xf0, 0x43, 0xfc,
                                                0x18, 0xb8, 0xfb, 0xca };

struct entitlement_spec {
	const char *key;
	uint32_t bit;
};

static const struct entitlement_spec entitlement_table[] = {
	{ "com.apple.private.skylight.universal-owner",
	  MAK4_OWNERSHIP_ENTITLED_UNIVERSAL },
	{ "com.apple.private.skylight.windowmanager",
	  MAK4_OWNERSHIP_ENTITLED_WINDOWMANAGER },
	{ "com.apple.private.SkyLight.systemgestures",
	  MAK4_OWNERSHIP_ENTITLED_SYSTEM_GESTURES },
	{ "com.apple.private.skylight.desktop-effects",
	  MAK4_OWNERSHIP_ENTITLED_DESKTOP_EFFECTS },
	{ "com.apple.private.wallpaper", MAK4_OWNERSHIP_ENTITLED_WALLPAPER },
	{ "com.apple.private.windowmanager",
	  MAK4_OWNERSHIP_ENTITLED_WM_CLIENT },
	{ "com.apple.private.dock.spaces",
	  MAK4_OWNERSHIP_ENTITLED_DOCK_SPACES }
};

int
mak4_dock_ownership_self_entitled(const char *key)
{
	SecTaskRef task;
	CFStringRef name;
	CFTypeRef val;
	int entitled = 0;

	if (!key || !*key)
		return 0;
	if (!(task = SecTaskCreateFromSelf(NULL)))
		return 0;
	name = CFStringCreateWithCString(NULL, key, kCFStringEncodingUTF8);
	if (name) {
		val = SecTaskCopyValueForEntitlement(task, name, NULL);
		if (val) {
			if (CFGetTypeID(val) == CFBooleanGetTypeID() &&
			    CFBooleanGetValue((CFBooleanRef)val))
				entitled = 1;
			CFRelease(val);
		}
		CFRelease(name);
	}
	CFRelease(task);
	return entitled;
}

uint32_t
mak4_dock_ownership_entitlements(void)
{
	uint32_t mask = 0;
	size_t i;
	size_t n = sizeof(entitlement_table) / sizeof(entitlement_table[0]);

	for (i = 0; i < n; i++) {
		if (mak4_dock_ownership_self_entitled(
			    entitlement_table[i].key))
			mask |= entitlement_table[i].bit;
	}
	return mask;
}

static int
read_symbol_uuid(const void *symbol, uint8_t out[16])
{
	Dl_info info;
	struct mach_header_64 header;
	struct load_command cmd;
	struct uuid_command uuid;
	const unsigned char *cursor;
	size_t remaining;
	uint32_t i;
	int found = 0;

	if (!symbol || !out || !dladdr(symbol, &info) || !info.dli_fbase)
		return 0;
	memcpy(&header, info.dli_fbase, sizeof(header));
	if (header.magic != MH_MAGIC_64)
		return 0;
	cursor = (const unsigned char *)info.dli_fbase + sizeof(header);
	remaining = header.sizeofcmds;
	for (i = 0; i < header.ncmds; i++) {
		if (remaining < sizeof(cmd))
			return 0;
		memcpy(&cmd, cursor, sizeof(cmd));
		if (cmd.cmdsize < sizeof(cmd) || cmd.cmdsize > remaining ||
		    cmd.cmdsize % 8)
			return 0;
		if (cmd.cmd == LC_UUID) {
			if (found || cmd.cmdsize != sizeof(uuid))
				return 0;
			memcpy(&uuid, cursor, sizeof(uuid));
			memcpy(out, uuid.uuid, sizeof(uuid.uuid));
			found = 1;
		}
		cursor += cmd.cmdsize;
		remaining -= cmd.cmdsize;
	}
	return found && !remaining;
}

static kern_return_t
probe_checkin(const char *service)
{
	mach_port_t port = MACH_PORT_NULL;
	kern_return_t kr;

	kr = bootstrap_check_in(bootstrap_port, service, &port);
	if (kr == KERN_SUCCESS && MACH_PORT_VALID(port))
		mach_port_mod_refs(mach_task_self(), port,
		                   MACH_PORT_RIGHT_RECEIVE, -1);
	return kr;
}

int
mak4_dock_ownership_probe(struct mak4_dock_ownership_contract *out)
{
	void *lib;
	void *sym_conn;
	void *sym_owner;
	void *sym_create;
	void *sym_destroy;
	uint32_t (*main_conn)(void);
	CGError (*set_owner)(uint32_t);
	uint64_t (*space_create)(uint32_t, uint32_t, CFDictionaryRef);
	CGError (*space_destroy)(uint32_t, uint64_t);
	uint32_t cid;

	if (!out)
		return 0;
	memset(out, 0, sizeof(*out));
	out->universal_owner_rc = kCGErrorCannotComplete;
	out->amfi_plain_exit = -1;
	out->amfi_entitled_exit = -1;
	out->entitlements = mak4_dock_ownership_entitlements();
	out->dock_server_checkin = probe_checkin("com.apple.dock.server");
	out->dock_spaces_checkin = probe_checkin("com.apple.dock.spaces");
	out->dock_fullscreen_checkin =
		probe_checkin("com.apple.dock.fullscreen");
	out->dock_wallpaper_checkin =
		probe_checkin("com.apple.dock.remotedesktoppicture");

	lib = dlopen("/System/Library/PrivateFrameworks/SkyLight.framework/"
	             "SkyLight",
	             RTLD_LAZY | RTLD_LOCAL);
	if (!lib)
		return 0;
	sym_conn = dlsym(lib, "SLSMainConnectionID");
	sym_owner = dlsym(lib, "SLSSetUniversalOwner");
	sym_create = dlsym(lib, "SLSSpaceCreate");
	sym_destroy = dlsym(lib, "SLSSpaceDestroy");
	if (!mak4_skylight_build(sym_conn) ||
	    !mak4_skylight_build(sym_owner) ||
	    !mak4_skylight_build(sym_create) ||
	    !mak4_skylight_build(sym_destroy))
		return 0;
	out->skylight_admitted = 1;
	out->skylight_uuid_valid =
		read_symbol_uuid(sym_owner, out->skylight_uuid);

	main_conn = (uint32_t (*)(void))sym_conn;
	set_owner = (CGError (*)(uint32_t))sym_owner;
	space_create =
		(uint64_t (*)(uint32_t, uint32_t, CFDictionaryRef))sym_create;
	space_destroy = (CGError (*)(uint32_t, uint64_t))sym_destroy;

	(void)CGMainDisplayID();
	cid = main_conn();
	if (!cid)
		return 0;
	out->universal_owner_rc = set_owner(cid);
	out->managed_space_id = space_create(cid, 0, NULL);
	if (out->managed_space_id)
		(void)space_destroy(cid, out->managed_space_id);
	return 1;
}

static int
copy_file(const char *src, const char *dst, mode_t mode)
{
	char buf[16384];
	int in_fd = -1;
	int out_fd = -1;
	ssize_t n;
	int ok = 0;

	if ((in_fd = open(src, O_RDONLY)) < 0)
		return 0;
	if ((out_fd = open(dst, O_WRONLY | O_CREAT | O_EXCL, mode)) < 0)
		goto cleanup;
	while ((n = read(in_fd, buf, sizeof(buf))) > 0) {
		ssize_t off = 0;
		while (off < n) {
			ssize_t w =
				write(out_fd, buf + off, (size_t)(n - off));
			if (w < 0) {
				if (errno == EINTR)
					continue;
				goto cleanup;
			}
			off += w;
		}
	}
	if (n == 0)
		ok = 1;
cleanup:
	if (out_fd >= 0 && close(out_fd) < 0)
		ok = 0;
	if (in_fd >= 0)
		close(in_fd);
	return ok;
}

static int
write_text(const char *path, const char *text)
{
	int fd;
	size_t len;
	size_t off = 0;

	if ((fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0600)) < 0)
		return 0;
	len = strlen(text);
	while (off < len) {
		ssize_t w = write(fd, text + off, len - off);
		if (w < 0) {
			if (errno == EINTR)
				continue;
			close(fd);
			return 0;
		}
		off += (size_t)w;
	}
	return close(fd) == 0;
}

static int
run_child(char *const argv[], int suppress_io, int *sig_out, int *exit_out)
{
	posix_spawn_file_actions_t actions;
	int have_actions = 0;
	pid_t pid = -1;
	int status = 0;
	int rc;

	*sig_out = 0;
	*exit_out = -1;
	if (suppress_io) {
		if (posix_spawn_file_actions_init(&actions) != 0)
			return 0;
		have_actions = 1;
		if (posix_spawn_file_actions_addopen(&actions, STDIN_FILENO,
		                                     "/dev/null", O_RDONLY,
		                                     0) != 0 ||
		    posix_spawn_file_actions_addopen(&actions, STDOUT_FILENO,
		                                     "/dev/null", O_WRONLY,
		                                     0) != 0 ||
		    posix_spawn_file_actions_addopen(&actions, STDERR_FILENO,
		                                     "/dev/null", O_WRONLY,
		                                     0) != 0) {
			posix_spawn_file_actions_destroy(&actions);
			return 0;
		}
	}
	rc = posix_spawn(&pid, argv[0], have_actions ? &actions : NULL, NULL,
	                 argv, environ);
	if (have_actions)
		posix_spawn_file_actions_destroy(&actions);
	if (rc != 0)
		return 0;
	while (waitpid(pid, &status, 0) < 0) {
		if (errno != EINTR)
			return 0;
	}
	if (WIFEXITED(status)) {
		*exit_out = WEXITSTATUS(status);
		return 1;
	}
	if (WIFSIGNALED(status)) {
		*sig_out = WTERMSIG(status);
		return 1;
	}
	return 0;
}

int
mak4_dock_ownership_amfi_probe(const char *helper, int *plain_exit,
                               int *entitled_sig, int *entitled_exit)
{
	static const char plist_xml[] =
		"<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
		"<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" "
		"\"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
		"<plist version=\"1.0\">\n<dict>\n"
		"\t<key>com.apple.private.skylight.universal-owner</key>\n"
		"\t<true/>\n</dict>\n</plist>\n";
	char dir[] = "/tmp/mak4-amfi-XXXXXX";
	char plain[128];
	char entitled[128];
	char plist[128];
	char *sign_plain[6];
	char *sign_entitled[8];
	char *run_plain[3];
	char *run_entitled[3];
	int sig = 0;
	int code = -1;
	int ok = 0;

	if (!helper || !*helper || !plain_exit || !entitled_sig ||
	    !entitled_exit)
		return 0;
	*plain_exit = -1;
	*entitled_sig = 0;
	*entitled_exit = -1;
	if (!mkdtemp(dir))
		return 0;
	snprintf(plain, sizeof(plain), "%s/plain", dir);
	snprintf(entitled, sizeof(entitled), "%s/entitled", dir);
	snprintf(plist, sizeof(plist), "%s/entitlements.plist", dir);
	if (!copy_file(helper, plain, 0700) ||
	    !copy_file(helper, entitled, 0700) ||
	    !write_text(plist, plist_xml))
		goto cleanup;

	sign_plain[0] = "/usr/bin/codesign";
	sign_plain[1] = "--force";
	sign_plain[2] = "--sign";
	sign_plain[3] = "-";
	sign_plain[4] = plain;
	sign_plain[5] = NULL;
	if (!run_child(sign_plain, 1, &sig, &code) || sig || code != 0)
		goto cleanup;

	run_plain[0] = plain;
	run_plain[1] = "--amfi-noop";
	run_plain[2] = NULL;
	if (!run_child(run_plain, 1, &sig, plain_exit) || sig)
		goto cleanup;

	sign_entitled[0] = "/usr/bin/codesign";
	sign_entitled[1] = "--force";
	sign_entitled[2] = "--sign";
	sign_entitled[3] = "-";
	sign_entitled[4] = "--entitlements";
	sign_entitled[5] = plist;
	sign_entitled[6] = entitled;
	sign_entitled[7] = NULL;
	if (!run_child(sign_entitled, 1, &sig, &code) || sig || code != 0)
		goto cleanup;

	run_entitled[0] = entitled;
	run_entitled[1] = "--amfi-noop";
	run_entitled[2] = NULL;
	if (!run_child(run_entitled, 1, entitled_sig, entitled_exit))
		goto cleanup;
	ok = 1;
cleanup:
	unlink(plist);
	unlink(entitled);
	unlink(plain);
	rmdir(dir);
	return ok;
}

int
mak4_dock_ownership_transferable(const struct mak4_dock_ownership_contract *c)
{
	const uint32_t required = MAK4_OWNERSHIP_ENTITLED_UNIVERSAL |
	                          MAK4_OWNERSHIP_ENTITLED_SYSTEM_GESTURES |
	                          MAK4_OWNERSHIP_ENTITLED_WALLPAPER |
	                          MAK4_OWNERSHIP_ENTITLED_WM_CLIENT;

	if (!c || !c->skylight_admitted)
		return 0;
	if ((c->entitlements & required) != required)
		return 0;
	if (c->universal_owner_rc != kCGErrorSuccess)
		return 0;
	if (!c->managed_space_id)
		return 0;
	if (c->dock_server_checkin != KERN_SUCCESS ||
	    c->dock_spaces_checkin != KERN_SUCCESS ||
	    c->dock_fullscreen_checkin != KERN_SUCCESS ||
	    c->dock_wallpaper_checkin != KERN_SUCCESS)
		return 0;
	if (c->amfi_checked &&
	    (c->amfi_plain_exit != 0 || c->amfi_entitled_signal != 0 ||
	     c->amfi_entitled_exit != 0))
		return 0;
	return 1;
}

void
mak4_dock_ownership_format_uuid(const uint8_t uuid[16], char out[37])
{
	if (!uuid || !out)
		return;
	snprintf(out, 37,
	         "%02X%02X%02X%02X-%02X%02X-%02X%02X-%02X%02X-"
	         "%02X%02X%02X%02X%02X%02X",
	         uuid[0], uuid[1], uuid[2], uuid[3], uuid[4], uuid[5], uuid[6],
	         uuid[7], uuid[8], uuid[9], uuid[10], uuid[11], uuid[12],
	         uuid[13], uuid[14], uuid[15]);
}
