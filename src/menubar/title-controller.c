/* Loads the title/status renderer into owners; observes launches without polling. */
#include <CommonCrypto/CommonDigest.h>
#include <CoreFoundation/CoreFoundation.h>
#include <copyfile.h>
#include <dirent.h>
#include <dispatch/dispatch.h>
#include <err.h>
#include <errno.h>
#include <fcntl.h>
#include <libgen.h>
#include <limits.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../asset-path.h"
#include "../cache-publish.h"
#include "../inject/api.h"
#include "../objc.h"
#include "../panel/ready.h"
#include "control-client.h"
#include "owner-batch.h"
#include "owner-record.h"
#include "owner-set.h"
#include "title-controller.h"

#ifdef MAK4_STATUS_CAPABILITY
#include <ApplicationServices/ApplicationServices.h>
#include <mach/mach.h>
#include <servers/bootstrap.h>
#include "../inject/task-port.h"
#include "status-offer.h"
#endif

extern char *sandbox_extension_issue_file(const char *, const char *, unsigned);
extern id NSTemporaryDirectory(void);
extern void *objc_autoreleasePoolPush(void);
extern void objc_autoreleasePoolPop(void *);

#ifndef MAK4_MENU_RUNTIME
#define MAK4_MENU_RUNTIME "menubar-titles"
#define MAK4_MENU_ENTRY "mak4_menubar_titles_call"
#define MAK4_MENU_STATE "menu-titles"
#define MAK4_MENU_STYLE "/assets/tray/colors"
#define MAK4_MENU_STYLE_FILE "colors"
#endif

#ifndef MAK4_TITLE_CONTROLLER_TEST
static const char *const runtime_name = MAK4_MENU_RUNTIME;
static char library_path[PATH_MAX], style_dir[PATH_MAX], state_dir[PATH_MAX];
static char *extension_token;
#ifndef MAK4_STATUS_CAPABILITY
static dispatch_queue_t work_queue;
static struct mak4_owner_set seen_owners;
#endif
#endif

static int fail_err(char *err, size_t cap, const char *fmt, ...) {
	va_list ap;
	if (err && cap) { va_start(ap, fmt); vsnprintf(err, cap, fmt, ap); va_end(ap); }
	return -1;
}

static int is_mode(const char *p, mode_t m) { struct stat st; return !stat(p, &st) && (st.st_mode & S_IFMT) == m; }

static int mkdirs(const char *path) {
	char tmp[PATH_MAX], *p;
	if (snprintf(tmp, sizeof(tmp), "%s", path) >= (int)sizeof(tmp)) { errno = ENAMETOOLONG; return -1; }
	for (p = tmp + 1; *p; p++)
		if (*p == '/') { *p = '\0'; if (mkdir(tmp, 0755) && errno != EEXIST) return -1; *p = '/'; }
	return (!mkdir(tmp, 0755) || errno == EEXIST) ? 0 : -1;
}

static int open_temp(const char *dst, char *tmp, size_t cap, mode_t mode) {
	if (snprintf(tmp, cap, "%s.tmp.%d", dst, (int)getpid()) >= (int)cap) { errno = ENAMETOOLONG; return -1; }
	return open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, mode);
}

static int commit_temp(int fd, const char *tmp, const char *dst) {
	if (!close(fd) && !rename(tmp, dst)) return 0;
	unlink(tmp);
	return -1;
}

static int copy_file_overwrite(const char *src, const char *dst, mode_t mode) {
	char tmp[PATH_MAX];
	int in = open(src, O_RDONLY | O_CLOEXEC), out;
	if (in < 0) return -1;
	if ((out = open_temp(dst, tmp, sizeof(tmp), mode)) < 0) { close(in); return -1; }
	if (fcopyfile(in, out, NULL, COPYFILE_DATA) || fchmod(out, mode)) {
		close(in); close(out); unlink(tmp); return -1;
	}
	close(in);
	return commit_temp(out, tmp, dst);
}

static void remove_tree(const char *path) {
	DIR *d;
	struct dirent *ent;
	char child[PATH_MAX];
	struct stat st;
	if (lstat(path, &st)) return;
	if (!S_ISDIR(st.st_mode)) { unlink(path); return; }
	if ((d = opendir(path))) {
		while ((ent = readdir(d)))
			if (strcmp(ent->d_name, ".") && strcmp(ent->d_name, "..") &&
			    snprintf(child, sizeof(child), "%s/%s", path, ent->d_name) < (int)sizeof(child))
				remove_tree(child);
		closedir(d);
	}
	rmdir(path);
}

static int read_file_bytes(const char *path, unsigned char **out_buf, size_t *out_len) {
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	struct stat st;
	unsigned char *buf;
	size_t off = 0;
	if (fd < 0) return -1;
	if (fstat(fd, &st) || !S_ISREG(st.st_mode)) { close(fd); errno = EINVAL; return -1; }
	*out_len = (size_t)st.st_size;
	if (!(buf = malloc(*out_len ? *out_len : 1))) { close(fd); return -1; }
	while (off < *out_len) {
		ssize_t n = read(fd, buf + off, *out_len - off);
		if (n < 0) { if (errno == EINTR) continue; free(buf); close(fd); return -1; }
		if (!n) break;
		off += (size_t)n;
	}
	close(fd);
	if (off != *out_len) { free(buf); errno = EIO; return -1; }
	*out_buf = buf;
	return 0;
}

static int write_file_atomic(const char *path, const void *buf, size_t len) {
	char tmp[PATH_MAX];
	int fd = open_temp(path, tmp, sizeof(tmp), 0644);
	size_t off = 0;
	if (fd < 0) return -1;
	while (off < len) {
		ssize_t n = write(fd, (const char *)buf + off, len - off);
		if (n < 0) { if (errno == EINTR) continue; close(fd); unlink(tmp); return -1; }
		off += (size_t)n;
	}
	return commit_temp(fd, tmp, path);
}

struct piece_entry { char *key; unsigned char *data; size_t len; };
struct piece_list { struct piece_entry *items; size_t count, cap; int has_manifest; };

static void piece_list_free(struct piece_list *list) {
	for (size_t i = 0; i < list->count; i++) { free(list->items[i].key); free(list->items[i].data); }
	free(list->items);
	memset(list, 0, sizeof(*list));
}

static int piece_filter(const struct dirent *ent) {
	const char *dot = strrchr(ent->d_name, '.');
	return !strcmp(ent->d_name, "pieces.tsv") || (dot && !strcmp(dot, ".png"));
}

static void sha256_chunk(CC_SHA256_CTX *fp, const void *buf, size_t len) {
	uint64_t ulen = (uint64_t)len;
	CC_SHA256_Update(fp, &ulen, sizeof(ulen));
	CC_SHA256_Update(fp, buf, (CC_LONG)len);
}

static void sha256_hex(const unsigned char digest[CC_SHA256_DIGEST_LENGTH], char hex[65]) {
	for (size_t i = 0; i < CC_SHA256_DIGEST_LENGTH; i++) snprintf(hex + i * 2, 3, "%02x", digest[i]);
}

static int load_pieces(const char *from, const char *prefix, struct piece_list *list,
    CC_SHA256_CTX *fp, char *err, size_t err_cap) {
	struct dirent **namelist = NULL;
	size_t plen = strlen(prefix);
	int n = scandir(from, &namelist, piece_filter, alphasort), i, rc = -1;
	if (n < 0)
		return fail_err(err, err_cap,
		                "cannot read panel piece directory: %s", from);
	for (i = 0; i < n; i++) {
		const char *name = namelist[i]->d_name;
		char path[PATH_MAX], *key;
		size_t klen = plen + strlen(name), dlen = 0;
		unsigned char *data = NULL;
		if (snprintf(path, sizeof(path), "%s/%s", from, name) >= (int)sizeof(path)) {
			rc = fail_err(err, err_cap, "panel piece path too long"); goto out;
		}
		if (read_file_bytes(path, &data, &dlen)) { rc = fail_err(err, err_cap, "cannot read panel piece"); goto out; }
		if (!(key = malloc(klen + 1))) { free(data); rc = fail_err(err, err_cap, "out of memory"); goto out; }
		memcpy(key, prefix, plen); memcpy(key + plen, name, klen - plen + 1);
		if (list->count == list->cap) {
			size_t next = list->cap ? list->cap * 2 : 32;
			struct piece_entry *grown = realloc(list->items, next * sizeof(*list->items));
			if (!grown) { free(key); free(data); rc = fail_err(err, err_cap, "out of memory"); goto out; }
			list->items = grown; list->cap = next;
		}
		if (!strcmp(key, "pieces.tsv")) list->has_manifest = 1;
		sha256_chunk(fp, key, klen); sha256_chunk(fp, data, dlen);
		list->items[list->count++] = (struct piece_entry){key, data, dlen};
	}
	rc = 0;
out:
	for (i = 0; i < n; i++) free(namelist[i]);
	free(namelist);
	return rc;
}

static int cache_panel_assets(const char *root, const char *source_library, const char *out_dir,
    id configured, char *cached, size_t cached_cap, char *err, size_t err_cap) {
	char legacy[PATH_MAX], dir[PATH_MAX], check[PATH_MAX], sub[PATH_MAX], hex[65], pattern[PATH_MAX], *temporary = NULL;
	struct piece_list pieces = {0};
	CC_SHA256_CTX fp;
	unsigned char digest[CC_SHA256_DIGEST_LENGTH];
	const struct { const char *sub, *prefix; int required; } dirs[] = {
		{NULL, "", 1}, {"solid", "solid/", 1}, {"menu", "menu/", 0},
	};
	int complete = 1, rc = -1;

	if (configured && !mak4_kind(configured, "NSString")) return fail_err(err, err_cap, "panelAssets must be a path");
	if (configured) {
		const char *mapped = mak4_asset_path(MSG(const char *, configured, "UTF8String"), legacy, sizeof(legacy));
		snprintf(dir, sizeof(dir), mapped[0] == '/' ? "%s" : "%s/%s", mapped[0] == '/' ? mapped : root, mapped);
	} else {
		if (!mak4_asset_dir(root, "panel", dir, sizeof(dir)))
			snprintf(dir, sizeof(dir), "%s/assets/panel", root);
		snprintf(check, sizeof(check), "%s/pieces.tsv", dir);
		if (!is_mode(check, S_IFREG) && source_library) {
			char lib_real[PATH_MAX];
			if (realpath(source_library, lib_real)) snprintf(dir, sizeof(dir), "%s/assets/panel", dirname(dirname(lib_real)));
		}
	}
	CC_SHA256_Init(&fp);
	for (size_t i = 0; i < sizeof(dirs) / sizeof(*dirs); i++) {
		if (dirs[i].sub) snprintf(sub, sizeof(sub), "%s/%s", dir, dirs[i].sub);
		else snprintf(sub, sizeof(sub), "%s", dir);
		if ((dirs[i].required || is_mode(sub, S_IFDIR)) && load_pieces(sub, dirs[i].prefix, &pieces, &fp, err, err_cap)) goto out;
	}
	if (!pieces.has_manifest) { fail_err(err, err_cap, "missing panel assets; run make assets"); goto out; }
	CC_SHA256_Final(digest, &fp); sha256_hex(digest, hex);
	if (snprintf(cached, cached_cap, "%s/panel-%s", out_dir, hex) >= (int)cached_cap) {
		fail_err(err, err_cap, "cached artwork path too long"); goto out;
	}
	for (size_t i = 0; i < pieces.count; i++) {
		char existing[PATH_MAX]; unsigned char *ebuf = NULL; size_t elen = 0;
		if (snprintf(existing, sizeof(existing), "%s/%s", cached, pieces.items[i].key) >= (int)sizeof(existing) ||
		    read_file_bytes(existing, &ebuf, &elen) || elen != pieces.items[i].len ||
		    (elen && memcmp(ebuf, pieces.items[i].data, elen))) { free(ebuf); complete = 0; break; }
		free(ebuf);
	}
	if (!complete) {
		if (snprintf(pattern, sizeof(pattern), "%s.retired.XXXXXX", cached) >= (int)sizeof(pattern) || !(temporary = mkdtemp(pattern))) {
			fail_err(err, err_cap, "cannot create panel artwork cache directory"); goto out;
		}
		for (size_t i = 0; i < pieces.count; i++) {
			char file[PATH_MAX], fcopy[PATH_MAX];
			if (snprintf(file, sizeof(file), "%s/%s", temporary, pieces.items[i].key) >= (int)sizeof(file)) {
				fail_err(err, err_cap, "panel piece path too long"); goto out;
			}
			snprintf(fcopy, sizeof(fcopy), "%s", file);
			if (mkdirs(dirname(fcopy)) || write_file_atomic(file, pieces.items[i].data, pieces.items[i].len)) {
				fail_err(err, err_cap, "cannot cache panel piece"); goto out;
			}
		}
		if (cache_publish(temporary, cached) < 0) { fail_err(err, err_cap, "publish panel artwork: %s", strerror(errno)); goto out; }
		temporary = NULL;
	}
	rc = 0;
out:
	if (temporary) remove_tree(temporary);
	piece_list_free(&pieces);
	return rc;
}

int mak4_title_copy_style(const char *root, const char *source_library, const char *out_dir,
    const char *menu_style, const char *menu_style_file, char *err, size_t err_cap) {
	const char *selected = getenv("MAK4_MENU_CONFIG"), *rel;
	char source[PATH_MAX], target[PATH_MAX], cached[PATH_MAX];
	void *pool;
	id bytes, parsed, config, encoded;
	int n;

	if (selected && *selected)
		n = selected[0] == '/' ? snprintf(source, sizeof(source), "%s", selected) : snprintf(source, sizeof(source), "%s/%s", root, selected);
	else {
		rel = menu_style[0] == '/' ? menu_style + 1 : menu_style;
		if (!strncmp(rel, "assets/", 7)) {
			const char *role = rel + 7, *slash = strchr(role, '/');
			if (slash && slash > role) {
				char rname[64], adir[PATH_MAX];
				size_t rlen = (size_t)(slash - role);
				if (rlen < sizeof(rname)) {
					memcpy(rname, role, rlen); rname[rlen] = '\0';
					if (mak4_asset_dir(root, rname, adir, sizeof(adir)))
						n = snprintf(source, sizeof(source), "%s%s", adir, slash);
					else n = snprintf(source, sizeof(source), "%s/%s", root, rel);
				} else n = snprintf(source, sizeof(source), "%s/%s", root, rel);
			} else n = snprintf(source, sizeof(source), "%s/%s", root, rel);
		} else
			n = snprintf(source, sizeof(source), "%s/%s", root, rel);
	}
	if (n >= (int)sizeof(source)) return fail_err(err, err_cap, "config path too long");
	if (snprintf(target, sizeof(target), "%s/%s", out_dir, menu_style_file) >= (int)sizeof(target))
		return fail_err(err, err_cap, "target style path too long");
	if (strcmp(menu_style_file, "bar.json"))
		return copy_file_overwrite(source, target, 0644) ? fail_err(err, err_cap, "cannot copy style file: %s", strerror(errno)) : 0;
	pool = objc_autoreleasePoolPush();
	bytes = MSG1(id, CLS("NSData"), "dataWithContentsOfFile:", id, STR(source));
	parsed = bytes ? MSG3(id, CLS("NSJSONSerialization"), "JSONObjectWithData:options:error:", id, bytes, unsigned long, 0, id *, NULL) : nil;
	if (!mak4_kind(parsed, "NSDictionary")) {
		objc_autoreleasePoolPop(pool);
		return copy_file_overwrite(source, target, 0644) ? fail_err(err, err_cap, "cannot copy bar configuration") : 0;
	}
	config = MSG(id, MSG(id, parsed, "mutableCopy"), "autorelease");
	if (mak4_get(config, "panelAssets") == (id)kCFBooleanFalse)
		MSG1(void, config, "removeObjectForKey:", id, STR("panelAssets"));
	else {
		if (cache_panel_assets(root, source_library, out_dir, mak4_get(config, "panelAssets"), cached, sizeof(cached), err, err_cap)) {
			objc_autoreleasePoolPop(pool); return -1;
		}
		mak4_put(config, "panelAssets", STR(cached));
	}
	encoded = MSG3(id, CLS("NSJSONSerialization"), "dataWithJSONObject:options:error:", id, config, unsigned long, 1, id *, NULL);
	if (!encoded || write_file_atomic(target, MSG(const void *, encoded, "bytes"), MSG(unsigned long, encoded, "length"))) {
		objc_autoreleasePoolPop(pool); return fail_err(err, err_cap, "cannot write bar configuration");
	}
	objc_autoreleasePoolPop(pool);
	return 0;
}

#ifndef MAK4_TITLE_CONTROLLER_TEST
static int
send_control(const char *path, pid_t pid, const char *command, const char *argument,
    char *reply, size_t reply_cap, char *err, size_t err_cap)
{
	CFDataRef response = NULL;
	int result = mak4_control_send_image(path, pid, command, argument, &response);
	CFIndex len;

	if (!result)
		return 0;
	if (result < 0)
		return fail_err(err, err_cap, "menu runtime delivery failed (%d); command was not replayed", result);
	len = response ? CFDataGetLength(response) : 0;
	if (reply && reply_cap) {
		size_t n = (size_t)len < reply_cap - 1 ? (size_t)len : reply_cap - 1;
		if (n) memcpy(reply, CFDataGetBytePtr(response), n);
		reply[n] = '\0';
	}
	if (response) CFRelease(response);
	return 1;
}

#ifndef MAK4_STATUS_CAPABILITY
static const char *app_name(id app) {
	id lname = MSG(id, app, "localizedName");
	const char *cname = lname ? MSG(const char *, lname, "UTF8String") : NULL;
	return cname ? cname : "App";
}

static int eligible(id app) {
	static id list;
	id bundle;
	long pol;
	if (!list) {
		const char *env = getenv("MAK4_MENU_EXCLUDE");
		id parts = MSG1(id, STR(env ? env : ""), "componentsSeparatedByString:", id, STR(","));
		list = MSG(id, MSG1(id, CLS("NSSet"), "setWithArray:", id, parts), "retain");
	}
	bundle = MSG(id, app, "bundleIdentifier");
	if (bundle && MSG1(BOOL, list, "containsObject:", id, bundle)) return 0;
	pol = MSG(long, app, "activationPolicy");
#ifdef MAK4_MENU_INCLUDE_ACCESSORY
	if (pol != 0 && pol != 1) return 0;
#else
	if (pol != 0) return 0;
#endif
	return !MSG(BOOL, app, "isTerminated") && MSG(int, app, "processIdentifier") != getpid();
}

static int loaded(pid_t pid) { struct mak4_owner owner; return mak4_owner_read(state_dir, runtime_name, pid, &owner) == MAK4_OWNER_LOADED; }
#endif

#ifdef MAK4_STATUS_CAPABILITY
static const int accessibility_ok = 0;
#else
static const int accessibility_ok = 1;
#endif

static int unsent(struct mak4_owner *owner, const char *name, const char *command, int unloaded, const char *why) {
	switch (mak4_owner_unsent(owner, command, unloaded, accessibility_ok)) {
	case MAK4_OWNER_NATIVE: printf("%s [%d]: PASS: already using native menu titles.\n", name, owner->pid); return 1;
	case MAK4_OWNER_GONE: printf("%s [%d]: PASS: exited before the runtime command.\n", name, owner->pid); return 1;
	case MAK4_OWNER_AX: printf("%s [%d]: PASS: native menu actions available through accessibility; runtime unavailable: %s\n", name, owner->pid, why); return 1;
	default: return 0;
	}
}

#ifdef MAK4_STATUS_CAPABILITY
static void
wake_status_accessibility(pid_t pid)
{
	AXUIElementRef app;
	CFTypeRef children = NULL;

	if (!AXIsProcessTrusted() || !(app = AXUIElementCreateApplication(pid)))
		return;
	AXUIElementSetMessagingTimeout(app, 0.25f);
	if (AXUIElementCopyAttributeValue(app, kAXChildrenAttribute, &children) == kAXErrorSuccess &&
	    children)
		CFRelease(children);
	CFRelease(app);
}

static void
status_service(char *buf, size_t cap)
{
	const char *channel = getenv("MAK4_PANEL_CHANNEL");

	snprintf(buf, cap, "org.mak4.panel.status-control%s%s",
	         channel && *channel ? "." : "",
	         channel && *channel ? channel : "");
}

static int
status_reply_live(const char *reply)
{
	return !strncmp(reply, "PASS:", 5) &&
	       strstr(reply, "directTransport=1,") &&
	       strstr(reply, "pixelLastResult=0,") &&
	       strstr(reply, "restricted=0,");
}

static int
status_has_host_right(pid_t pid, const char *service)
{
	mach_port_t host = MACH_PORT_NULL, task = MACH_PORT_NULL, extracted;
	mach_msg_type_name_t disp;
	ipc_info_space_t info;
	ipc_info_name_array_t names = NULL;
	ipc_info_tree_name_array_t tree = NULL;
	mach_msg_type_number_t count = 0, trees = 0, i;
	natural_t object = 0;
	kern_return_t kr;
	int found = 0;

	if (pid <= 0 || pid == getpid())
		return 0;
	kr = bootstrap_look_up(bootstrap_port, service, &host);
	if (kr == BOOTSTRAP_UNKNOWN_SERVICE)
		return -1;
	if (kr != KERN_SUCCESS)
		return 0;
	if (mach_port_space_info(mach_task_self(), &info, &names, &count,
	                         &tree, &trees) == KERN_SUCCESS) {
		if (trees)
			vm_deallocate(mach_task_self(), (vm_address_t)tree,
			              trees * sizeof(*tree));
		for (i = 0; i < count; i++)
			if (names[i].iin_name == host &&
			    (names[i].iin_type & MACH_PORT_TYPE_SEND)) {
				object = names[i].iin_object;
				break;
			}
		if (names)
			vm_deallocate(mach_task_self(), (vm_address_t)names,
			              count * sizeof(*names));
	}
	if (!object ||
	    mak4_task_for_pid(pid, &task) != KERN_SUCCESS)
		goto done;
	names = NULL;
	tree = NULL;
	count = trees = 0;
	if (mach_port_space_info(task, &info, &names, &count, &tree, &trees) !=
	    KERN_SUCCESS)
		goto done;
	if (trees)
		vm_deallocate(mach_task_self(), (vm_address_t)tree,
		              trees * sizeof(*tree));
	for (i = 0; i < count; i++) {
		if (!(names[i].iin_type & MACH_PORT_TYPE_SEND) ||
		    names[i].iin_object != object ||
		    mach_port_extract_right(task, names[i].iin_name,
		                            MACH_MSG_TYPE_COPY_SEND,
		                            &extracted, &disp) != KERN_SUCCESS)
			continue;
		if (extracted == host && disp == MACH_MSG_TYPE_PORT_SEND)
			found = 1;
		mach_port_deallocate(mach_task_self(), extracted);
		if (found)
			break;
	}
	if (names)
		vm_deallocate(mach_task_self(), (vm_address_t)names,
		              count * sizeof(*names));
done:
	if (MACH_PORT_VALID(task))
		mach_port_deallocate(mach_task_self(), task);
	if (MACH_PORT_VALID(host))
		mach_port_deallocate(mach_task_self(), host);
	return found;
}

static void
offer_status_capability(pid_t pid, const char *name, const char *selected,
                        const char *tok, const char *service, int has_control)
{
	kern_return_t offered;

	offered = mak4_status_offer(
		pid, service, ^int(mach_port_t port, task_t task, int *owned) {
		  char port_arg[32], oreply[4096], oerr[512];
		  CFDataRef resp = NULL;
		  CFIndex len;
		  size_t n;
		  int crc;

		  snprintf(port_arg, sizeof(port_arg), "%u", (unsigned)port);
		  if (has_control) {
			  crc = mak4_control_send_image(selected, pid,
			                                "remote-capability",
			                                port_arg, &resp);
			  if (crc > 0) {
				  len = resp ? CFDataGetLength(resp) : 0;
				  n = (size_t)len < sizeof(oreply) - 1 ?
				              (size_t)len :
				              sizeof(oreply) - 1;
				  if (n)
					  memcpy(oreply,
					         CFDataGetBytePtr(resp), n);
				  oreply[n] = '\0';
				  if (resp)
					  CFRelease(resp);
				  if (!strncmp(oreply, "PASS:", 5))
					  return 1;
				  fprintf(stderr, "%s [%d]: %s", name,
				          (int)pid, oreply);
				  return 0;
			  }
			  if (resp)
				  CFRelease(resp);
			  if (crc < 0) {
				  fprintf(stderr,
				          "%s [%d]: status capability "
				          "control: %d\n",
				          name, (int)pid, crc);
				  return crc == kCFMessagePortReceiveTimeout ?
				                 -1 :
				                 0;
			  }
		  }
		  if (mak4_inject_run_with_right(
			      pid, selected, "remote-capability", port_arg,
			      tok, MAK4_MENU_ENTRY, task, port, owned, oreply,
			      sizeof(oreply), oerr, sizeof(oerr))) {
			  fprintf(stderr, "%s [%d]: status capability: %s\n",
			          name, (int)pid, oerr);
			  return *owned ? -1 : 0;
		  }
		  if (!strncmp(oreply, "PASS:", 5))
			  return 1;
		  fprintf(stderr, "%s [%d]: %s", name, (int)pid, oreply);
		  return 0;
		});
	if (offered != KERN_SUCCESS && offered != BOOTSTRAP_UNKNOWN_SERVICE)
		fprintf(stderr, "%s [%d]: status capability offer: %s (%d)\n",
		        name, (int)pid, mach_error_string(offered), offered);
}
#endif

static int
apply(pid_t pid, const char *name, const char *command)
{
	struct mak4_owner owner;
	char record[PATH_MAX], selected[PATH_MAX], reply[4096] = "", errbuf[512] = "";
	const char *arg = !strcmp(command, "set") ? style_dir : "", *tok = extension_token ? extension_token : "";
	int rc, success;

	mak4_owner_read(state_dir, runtime_name, pid, &owner);
	if (!owner.birth && owner.state != MAK4_OWNER_EXITED) {
		snprintf(errbuf, sizeof(errbuf), "cannot identify menu-owner process");
		goto failed;
	}
	if (owner.state == MAK4_OWNER_EXITED && unsent(&owner, name, command, 0, ""))
		return 1;
	snprintf(record, sizeof(record), "%s/%d.loaded", state_dir, (int)pid);
	snprintf(selected, sizeof(selected), "%s",
	    (strcmp(command, "set") && strcmp(command, "inspect") && *owner.runtime) ? owner.runtime : library_path);

#ifdef MAK4_STATUS_CAPABILITY
	if (!strcmp(command, "set")) {
		char service[256], vreply[4096] = "";
		int vrc, loaded_same, need_offer = 1;

		status_service(service, sizeof(service));
		vrc = send_control(selected, pid, "verify", "", vreply,
		                   sizeof(vreply), errbuf, sizeof(errbuf));
		if (vrc < 0)
			goto failed;
		loaded_same = owner.state == MAK4_OWNER_LOADED &&
		              !strcmp(owner.runtime, selected);
		if ((vrc == 1 && status_reply_live(vreply)) ||
		    (!vrc && loaded_same)) {
			if (status_has_host_right(pid, service) != 0)
				need_offer = 0;
		}
		if (need_offer)
			offer_status_capability(pid, name, selected, tok,
			                        service, vrc == 1);
	}
	if (!strcmp(command, "set") || !strcmp(command, "refresh"))
		wake_status_accessibility(pid);
#endif

	if ((rc = send_control(selected, pid, command, arg, reply, sizeof(reply), errbuf, sizeof(errbuf))) < 0)
		goto failed;
	if (!rc) {
		if (!strcmp(command, "restore") && owner.state != MAK4_OWNER_LOADED &&
		    unsent(&owner, name, command, 0, ""))
			return 1;
		if (!strcmp(command, "set") || !strcmp(command, "inspect")) {
			char load_err[512] = "";
			int load_rc = mak4_inject_run(pid, selected, "", "", tok, "", "", 0,
			    NULL, 0, load_err, sizeof(load_err));
			rc = send_control(selected, pid, command, arg, reply, sizeof(reply), errbuf, sizeof(errbuf));
			if (rc < 0) goto failed;
			if (!rc) {
				if (load_rc) { snprintf(errbuf, sizeof(errbuf), "%s", load_err); goto failed; }
				if (mak4_inject_run(pid, selected, command, arg, tok, "", MAK4_MENU_ENTRY,
				    0, reply, sizeof(reply), errbuf, sizeof(errbuf)))
					goto failed;
			}
		} else if (mak4_inject_run(pid, selected, command, "", "", "", MAK4_MENU_ENTRY,
		    !strcmp(command, "refresh"), reply, sizeof(reply), errbuf, sizeof(errbuf)))
			goto failed;
	}
	success = !strncmp(reply, "PASS:", 5);
	if (success && (!strcmp(command, "set") || !strcmp(command, "verify"))) {
		if (mak4_owner_write(state_dir, &owner, selected) < 0) {
			snprintf(errbuf, sizeof(errbuf), "cannot record menu owner: %s", strerror(errno));
			goto failed;
		}
	} else if (success && !strcmp(command, "restore"))
		unlink(record);
	printf("%s [%d]: %s", name, (int)pid, reply);
	fflush(stdout);
	return success;

failed:
	if (unsent(&owner, name, command, !strncmp(errbuf, "runtime unavailable:", 20), errbuf))
		return 1;
	if (mak4_owner_wait_exit(pid)) {
		printf("%s [%d]: PASS: exited before the runtime command.\n", name, (int)pid);
		return 1;
	}
	fprintf(stderr, "%s [%d]: %s\n", name, (int)pid, errbuf);
	return 0;
}

#ifndef MAK4_STATUS_CAPABILITY
struct apply_task_ctx { pid_t pid; char *name; };

static void apply_set_async(void *ctx) {
	struct apply_task_ctx *t = ctx;
	void *pool = objc_autoreleasePoolPush();
	apply(t->pid, t->name, "set");
	objc_autoreleasePoolPop(pool);
	free(t->name); free(t);
}

static void forget_async(void *ctx) {
	pid_t pid = (pid_t)(intptr_t)ctx;
	char record[PATH_MAX];
	mak4_inject_forget(pid);
	snprintf(record, sizeof(record), "%s/%d.loaded", state_dir, (int)pid);
	unlink(record);
}

static void watcher_add_app(id app, int initial) {
	pid_t pid;
	int added;
	if (!eligible(app)) return;
	pid = MSG(int, app, "processIdentifier");
	if ((added = mak4_owner_set_seen(&seen_owners, pid)) < 0) err(1, "menu owner set");
	if (added && !(initial && getenv("MAK4_MENU_INITIALIZED") && loaded(pid))) {
		struct apply_task_ctx *t = malloc(sizeof(*t));
		if (!t || !(t->name = strdup(app_name(app)))) err(1, "menu owner task");
		t->pid = pid;
		dispatch_async_f(work_queue, t, apply_set_async);
	}
}

static id note_app(id note) { return mak4_get(MSG(id, note, "userInfo"), "NSWorkspaceApplicationKey"); }
static void watcher_launched(id self, SEL _cmd, id note) { id app; (void)self; (void)_cmd; if ((app = note_app(note))) watcher_add_app(app, 0); }

static void watcher_terminated(id self, SEL _cmd, id note) {
	id app = note_app(note);
	pid_t pid;
	(void)self; (void)_cmd;
	if (app && mak4_owner_set_remove(&seen_owners, pid = MSG(int, app, "processIdentifier")))
		dispatch_async_f(work_queue, (void *)(intptr_t)pid, forget_async);
}

static id start_watcher(void) {
	Class cls = objc_allocateClassPair(objc_getClass("NSObject"), "MAK4MenuOwnerWatcher", 0);
	id watcher, ws = MSG(id, CLS("NSWorkspace"), "sharedWorkspace");
	id center = MSG(id, ws, "notificationCenter"), apps = MSG(id, ws, "runningApplications");
	if (!cls) cls = objc_getClass("MAK4MenuOwnerWatcher");
	else {
		class_addMethod(cls, sel_registerName("launched:"), (IMP)watcher_launched, "v@:@");
		class_addMethod(cls, sel_registerName("terminated:"), (IMP)watcher_terminated, "v@:@");
		objc_registerClassPair(cls);
	}
	watcher = MSG(id, MSG(id, (id)cls, "alloc"), "init");
	MSG4(void, center, "addObserver:selector:name:object:", id, watcher,
	    SEL, sel_registerName("launched:"), id, STR("NSWorkspaceDidLaunchApplicationNotification"), id, nil);
	MSG4(void, center, "addObserver:selector:name:object:", id, watcher,
	    SEL, sel_registerName("terminated:"), id, STR("NSWorkspaceDidTerminateApplicationNotification"), id, nil);
	for (unsigned long i = 0, count = mak4_count(apps); i < count; i++) watcher_add_app(mak4_at(apps, i), 1);
	return watcher;
}

struct batch_target { pid_t pid; char *name; };
struct batch_ctx { struct batch_target *targets; const char *command; unsigned failures; };

static void apply_batch_one(void *context, size_t idx) {
	struct batch_ctx *ctx = context;
	void *pool = objc_autoreleasePoolPush();
	if (!apply(ctx->targets[idx].pid, ctx->targets[idx].name, ctx->command))
		__atomic_add_fetch(&ctx->failures, 1, __ATOMIC_RELAXED);
	objc_autoreleasePoolPop(pool);
}
#endif

static int fail_msg(const char *fmt, ...) {
	va_list ap;
	fprintf(stderr, "%s: ", runtime_name);
	va_start(ap, fmt); vfprintf(stderr, fmt, ap); va_end(ap);
	fputc('\n', stderr);
	return 1;
}

int
main(int argc, char **argv)
{
	void *pool = objc_autoreleasePoolPush();
	const char *verb, *command, *tmp_cstr;
	char source[PATH_MAX], errbuf[512], hex[65];
	unsigned char *bytes = NULL, digest[CC_SHA256_DIGEST_LENGTH];
	size_t blen = 0;
	id tmpdir;
	int status = 1;

	if (argc < 3) {
#ifdef MAK4_MENU_SUPPORT_REFRESH
		fprintf(stderr, "usage: %s ROOT on|off|status|refresh|inspect (--pid PID | --pids PID... | APP...)\n", runtime_name);
#else
		fprintf(stderr, "usage: %s ROOT on|off|status|watch [--pid PID | --pids PID... | APP...]\n", runtime_name);
#endif
		status = 2;
		goto out;
	}
	verb = argv[2];
#ifdef MAK4_MENU_SUPPORT_REFRESH
	if (!strcmp(verb, "on") || !strcmp(verb, "off") || !strcmp(verb, "status") ||
	    !strcmp(verb, "refresh") || !strcmp(verb, "inspect")) {
		if (argc < 4) { status = fail_msg("an explicit status owner is required"); goto out; }
	} else { status = fail_msg("unknown command"); goto out; }
#else
	if (strcmp(verb, "on") && strcmp(verb, "off") && strcmp(verb, "status") && strcmp(verb, "watch"))
		{ status = fail_msg("unknown command"); goto out; }
#endif
	tmpdir = NSTemporaryDirectory();
	tmp_cstr = tmpdir ? MSG(const char *, tmpdir, "UTF8String") : "/tmp/";
	if (snprintf(state_dir, sizeof(state_dir), "%smak4/%s", tmp_cstr, MAK4_MENU_STATE) >= (int)sizeof(state_dir) ||
	    mkdirs(state_dir)) { status = fail_msg("cannot create state directory"); goto out; }
	if (snprintf(source, sizeof(source), "%s/build/%s.dylib", argv[1], runtime_name) >= (int)sizeof(source) ||
	    read_file_bytes(source, &bytes, &blen)) { status = fail_msg("%s.dylib is missing; run make", runtime_name); goto out; }
	CC_SHA256(bytes, (CC_LONG)blen, digest);
	free(bytes);
	sha256_hex(digest, hex);
	if (snprintf(library_path, sizeof(library_path), "%s/%s-%s.dylib", state_dir, runtime_name, hex) >= (int)sizeof(library_path))
		{ status = fail_msg("runtime path too long"); goto out; }
	if (!is_mode(library_path, S_IFREG) && copy_file_overwrite(source, library_path, 0755))
		{ status = fail_msg("cannot stage %s: %s", library_path, strerror(errno)); goto out; }
	if (!strcmp(verb, "on") || !strcmp(verb, "watch") || !strcmp(verb, "inspect")) {
		if (strcmp(verb, "inspect")) {
			snprintf(style_dir, sizeof(style_dir), "%s", state_dir);
			if (mak4_title_copy_style(argv[1], source, style_dir, MAK4_MENU_STYLE, MAK4_MENU_STYLE_FILE, errbuf, sizeof(errbuf)))
				{ status = fail_msg("%s", errbuf); goto out; }
		}
		if (!(extension_token = sandbox_extension_issue_file("com.apple.app-sandbox.read", state_dir, 0)))
			{ status = fail_msg("cannot issue sandbox read extension"); goto out; }
	}
	command = !strcmp(verb, "on") ? "set" : !strcmp(verb, "off") ? "restore" :
	    !strcmp(verb, "refresh") ? "refresh" : !strcmp(verb, "inspect") ? "inspect" : "verify";

#ifndef MAK4_STATUS_CAPABILITY
	if (!strcmp(verb, "watch")) {
		id watcher;
		if (argc != 3) { status = fail_msg("watch observes all regular GUI app launches; no app arguments"); goto out; }
		work_queue = dispatch_queue_create("org.mak4.menu-titles",
		    dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_UTILITY, 0));
		watcher = start_watcher();
		puts("Watching menu owners; no idle polling. Stop this watcher before turning titles off.");
		fflush(stdout);
		CFRunLoopPerformBlock(CFRunLoopGetCurrent(), kCFRunLoopCommonModes, ^{ mak4_panel_ready(); });
		MSG(void, MSG(id, CLS("NSRunLoop"), "currentRunLoop"), "run");
		(void)watcher; status = 0; goto out;
	}
#endif
	if (argc >= 4 && (!strcmp(argv[3], "--pids") || !strcmp(argv[3], "--pid"))) {
		int failed;
		if (!strcmp(argv[3], "--pid") && argc != 5) { status = fail_msg("one PID is required"); goto out; }
		failed = mak4_owner_batch(argc - 4, (const char *const *)(argv + 4), ^int(int pid) {
			void *inner = objc_autoreleasePoolPush();
			int ok = apply(pid, "App", command);
			objc_autoreleasePoolPop(inner);
			return ok;
		});
		if (failed < 0) { status = fail_msg("invalid PID list"); goto out; }
		status = failed ? 1 : 0; goto out;
	}
#ifdef MAK4_STATUS_CAPABILITY
	status = fail_msg("status runtime requires --pid or --pids");
#else
	{
		id apps = MSG(id, MSG(id, CLS("NSWorkspace"), "sharedWorkspace"), "runningApplications");
		unsigned long total = mak4_count(apps), idx;
		struct batch_target *targets = calloc(total ? total : 1, sizeof(*targets));
		size_t count = 0;
		if (!targets) { status = fail_msg("out of memory"); goto out; }
		for (idx = 0; idx < total; idx++) {
			id app = mak4_at(apps, idx);
			int matches = argc == 3;
			if (!eligible(app)) continue;
			for (int i = 3; i < argc && !matches; i++) {
				id last = MSG(id, MSG(id, app, "executableURL"), "lastPathComponent");
				const char *ln = app_name(app), *ex = last ? MSG(const char *, last, "UTF8String") : NULL;
				if ((ln && !strcmp(ln, argv[i])) || (ex && !strcmp(ex, argv[i]))) matches = 1;
			}
			if (matches)
				targets[count++] = (struct batch_target){MSG(int, app, "processIdentifier"), strdup(app_name(app))};
		}
		if (!count) { free(targets); status = fail_msg("no matching menu owners"); goto out; }
		{
			struct batch_ctx ctx = {targets, command, 0};
			dispatch_apply_f(count, dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), &ctx, apply_batch_one);
			printf("%zu apps checked, %u unavailable.\n", count, ctx.failures);
			status = ctx.failures ? 1 : 0;
		}
		for (idx = 0; idx < count; idx++) free(targets[idx].name);
		free(targets);
	}
#endif
out:
	objc_autoreleasePoolPop(pool);
	return status;
}
#endif
