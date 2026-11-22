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
#include <mach/mach.h>
#include <servers/bootstrap.h>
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
static char library_path[PATH_MAX];
static char *extension_token;
static char style_dir[PATH_MAX];
static char state_dir[PATH_MAX];
#ifndef MAK4_STATUS_CAPABILITY
static dispatch_queue_t work_queue;
static struct mak4_owner_set seen_owners;
#endif
#endif

static void
set_err(char *err, size_t cap, const char *fmt, ...)
{
	va_list ap;

	if (!err || !cap)
		return;
	va_start(ap, fmt);
	vsnprintf(err, cap, fmt, ap);
	va_end(ap);
}

static int
is_regular_file(const char *path)
{
	struct stat st;

	return stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

static int
is_directory(const char *path)
{
	struct stat st;

	return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static int
mkdirs(const char *path)
{
	char tmp[PATH_MAX], *p;

	if (snprintf(tmp, sizeof(tmp), "%s", path) >= (int)sizeof(tmp)) {
		errno = ENAMETOOLONG;
		return -1;
	}
	for (p = tmp + 1; *p; p++) {
		if (*p == '/') {
			*p = '\0';
			if (mkdir(tmp, 0755) != 0 && errno != EEXIST)
				return -1;
			*p = '/';
		}
	}
	return (mkdir(tmp, 0755) == 0 || errno == EEXIST) ? 0 : -1;
}

static int
copy_file_overwrite(const char *src, const char *dst, mode_t mode)
{
	char tmp[PATH_MAX];
	int in, out;

	if (snprintf(tmp, sizeof(tmp), "%s.tmp.%d", dst, (int)getpid()) >=
	    (int)sizeof(tmp)) {
		errno = ENAMETOOLONG;
		return -1;
	}
	if ((in = open(src, O_RDONLY | O_CLOEXEC)) < 0)
		return -1;
	out = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, mode);
	if (out < 0) {
		close(in);
		return -1;
	}
	if (fcopyfile(in, out, NULL, COPYFILE_DATA) != 0 ||
	    fchmod(out, mode) != 0 || close(out) != 0) {
		close(in);
		unlink(tmp);
		return -1;
	}
	close(in);
	if (rename(tmp, dst) != 0) {
		unlink(tmp);
		return -1;
	}
	return 0;
}

static void
remove_tree(const char *path)
{
	DIR *d;
	struct dirent *ent;
	char child[PATH_MAX];
	struct stat st;

	if (lstat(path, &st) != 0)
		return;
	if (!S_ISDIR(st.st_mode)) {
		unlink(path);
		return;
	}
	if ((d = opendir(path))) {
		while ((ent = readdir(d))) {
			if (!strcmp(ent->d_name, ".") ||
			    !strcmp(ent->d_name, ".."))
				continue;
			if (snprintf(child, sizeof(child), "%s/%s", path,
			    ent->d_name) < (int)sizeof(child))
				remove_tree(child);
		}
		closedir(d);
	}
	rmdir(path);
}

static int
read_file_bytes(const char *path, unsigned char **out_buf, size_t *out_len)
{
	int fd;
	struct stat st;
	unsigned char *buf;
	size_t off = 0;

	if ((fd = open(path, O_RDONLY | O_CLOEXEC)) < 0)
		return -1;
	if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
		close(fd);
		errno = EINVAL;
		return -1;
	}
	*out_len = (size_t)st.st_size;
	if (!(buf = malloc(*out_len ? *out_len : 1))) {
		close(fd);
		return -1;
	}
	while (off < *out_len) {
		ssize_t n = read(fd, buf + off, *out_len - off);
		if (n < 0) {
			if (errno == EINTR)
				continue;
			free(buf);
			close(fd);
			return -1;
		}
		if (n == 0)
			break;
		off += (size_t)n;
	}
	close(fd);
	if (off != *out_len) {
		free(buf);
		errno = EIO;
		return -1;
	}
	*out_buf = buf;
	return 0;
}

static int
write_file_atomic(const char *path, const void *buf, size_t len)
{
	char tmp[PATH_MAX];
	int fd;
	size_t off = 0;

	if (snprintf(tmp, sizeof(tmp), "%s.tmp.%d", path, (int)getpid()) >=
	    (int)sizeof(tmp)) {
		errno = ENAMETOOLONG;
		return -1;
	}
	if ((fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC,
	    0644)) < 0)
		return -1;
	while (off < len) {
		ssize_t n = write(fd, (const char *)buf + off, len - off);
		if (n < 0) {
			if (errno == EINTR)
				continue;
			close(fd);
			unlink(tmp);
			return -1;
		}
		off += (size_t)n;
	}
	if (close(fd) != 0) {
		unlink(tmp);
		return -1;
	}
	if (rename(tmp, path) != 0) {
		unlink(tmp);
		return -1;
	}
	return 0;
}

struct piece_entry {
	char *key;
	unsigned char *data;
	size_t len;
};

struct piece_list {
	struct piece_entry *items;
	size_t count, cap;
	int has_manifest;
};

static void
piece_list_free(struct piece_list *list)
{
	size_t i;

	for (i = 0; i < list->count; i++) {
		free(list->items[i].key);
		free(list->items[i].data);
	}
	free(list->items);
	memset(list, 0, sizeof(*list));
}

static int
piece_filter(const struct dirent *ent)
{
	const char *dot;

	if (!strcmp(ent->d_name, "pieces.tsv"))
		return 1;
	dot = strrchr(ent->d_name, '.');
	return dot && !strcmp(dot, ".png");
}

static int
load_pieces(const char *from, const char *prefix, struct piece_list *list,
    CC_SHA256_CTX *fp, char *err, size_t err_cap)
{
	struct dirent **namelist = NULL;
	int n, i;

	n = scandir(from, &namelist, piece_filter, alphasort);
	if (n < 0) {
		set_err(err, err_cap, "cannot read panel piece directory: %s",
		    from);
		return -1;
	}
	for (i = 0; i < n; i++) {
		const char *name = namelist[i]->d_name;
		char path[PATH_MAX];
		size_t klen, plen;
		char *key;
		unsigned char *data = NULL;
		size_t dlen = 0;
		uint64_t ulen;

		if (snprintf(path, sizeof(path), "%s/%s", from, name) >=
		    (int)sizeof(path)) {
			set_err(err, err_cap, "panel piece path too long");
			goto fail;
		}
		if (read_file_bytes(path, &data, &dlen) != 0) {
			set_err(err, err_cap, "cannot read panel piece");
			goto fail;
		}
		plen = strlen(prefix);
		klen = plen + strlen(name);
		if (!(key = malloc(klen + 1))) {
			free(data);
			set_err(err, err_cap, "out of memory");
			goto fail;
		}
		memcpy(key, prefix, plen);
		memcpy(key + plen, name, klen - plen + 1);

		if (list->count == list->cap) {
			size_t next = list->cap ? list->cap * 2 : 32;
			struct piece_entry *grown = realloc(list->items,
			    next * sizeof(*list->items));
			if (!grown) {
				free(key);
				free(data);
				set_err(err, err_cap, "out of memory");
				goto fail;
			}
			list->items = grown;
			list->cap = next;
		}
		if (!strcmp(key, "pieces.tsv"))
			list->has_manifest = 1;
		ulen = (uint64_t)klen;
		CC_SHA256_Update(fp, &ulen, sizeof(ulen));
		CC_SHA256_Update(fp, key, (CC_LONG)klen);
		ulen = (uint64_t)dlen;
		CC_SHA256_Update(fp, &ulen, sizeof(ulen));
		CC_SHA256_Update(fp, data, (CC_LONG)dlen);
		list->items[list->count].key = key;
		list->items[list->count].data = data;
		list->items[list->count].len = dlen;
		list->count++;
	}
	for (i = 0; i < n; i++)
		free(namelist[i]);
	free(namelist);
	return 0;

fail:
	for (; i < n; i++)
		free(namelist[i]);
	free(namelist);
	return -1;
}

int
mak4_title_copy_style(const char *root, const char *source_library,
    const char *out_dir, const char *menu_style, const char *menu_style_file,
    char *err, size_t err_cap)
{
	const char *selected = getenv("MAK4_MENU_CONFIG");
	char source[PATH_MAX], target[PATH_MAX];
	void *pool;
	id bytes, parsed, config;
	const char *rel;

	if (selected && *selected) {
		if (selected[0] == '/') {
			if (snprintf(source, sizeof(source), "%s", selected) >=
			    (int)sizeof(source)) {
				set_err(err, err_cap, "config path too long");
				return -1;
			}
		} else if (snprintf(source, sizeof(source), "%s/%s", root,
		    selected) >= (int)sizeof(source)) {
			set_err(err, err_cap, "config path too long");
			return -1;
		}
	} else {
		rel = menu_style[0] == '/' ? menu_style + 1 : menu_style;
		if (snprintf(source, sizeof(source), "%s/%s", root, rel) >=
		    (int)sizeof(source)) {
			set_err(err, err_cap, "config path too long");
			return -1;
		}
	}
	if (snprintf(target, sizeof(target), "%s/%s", out_dir,
	    menu_style_file) >= (int)sizeof(target)) {
		set_err(err, err_cap, "target style path too long");
		return -1;
	}
	if (strcmp(menu_style_file, "bar.json")) {
		if (copy_file_overwrite(source, target, 0644) != 0) {
			set_err(err, err_cap, "cannot copy style file: %s",
			    strerror(errno));
			return -1;
		}
		return 0;
	}

	pool = objc_autoreleasePoolPush();
	bytes = MSG1(id, CLS("NSData"), "dataWithContentsOfFile:", id,
	    STR(source));
	parsed = bytes ? MSG3(id, CLS("NSJSONSerialization"),
	    "JSONObjectWithData:options:error:", id, bytes, unsigned long, 0,
	    id *, NULL) : nil;
	if (!mak4_kind(parsed, "NSDictionary")) {
		objc_autoreleasePoolPop(pool);
		if (copy_file_overwrite(source, target, 0644) != 0) {
			set_err(err, err_cap, "cannot copy bar configuration");
			return -1;
		}
		return 0;
	}
	config = MSG(id, MSG(id, parsed, "mutableCopy"), "autorelease");
	if (mak4_get(config, "panelAssets") == (id)kCFBooleanFalse) {
		MSG1(void, config, "removeObjectForKey:", id,
		    STR("panelAssets"));
	} else {
		id configured = mak4_get(config, "panelAssets");
		char legacy[PATH_MAX], dir[PATH_MAX], check[PATH_MAX];
		char solid_dir[PATH_MAX], menu_dir[PATH_MAX];
		struct piece_list pieces = {0};
		CC_SHA256_CTX fp;
		unsigned char digest[CC_SHA256_DIGEST_LENGTH];
		char hex[65], cached[PATH_MAX];
		int complete = 1;
		size_t i;

		if (configured && !mak4_kind(configured, "NSString")) {
			objc_autoreleasePoolPop(pool);
			set_err(err, err_cap, "panelAssets must be a path");
			return -1;
		}
		if (configured) {
			const char *cstr = MSG(const char *, configured,
			    "UTF8String");
			const char *mapped = mak4_asset_path(cstr, legacy,
			    sizeof(legacy));
			if (mapped[0] == '/')
				snprintf(dir, sizeof(dir), "%s", mapped);
			else
				snprintf(dir, sizeof(dir), "%s/%s", root,
				    mapped);
		} else {
			snprintf(dir, sizeof(dir), "%s/assets/panel", root);
			snprintf(check, sizeof(check), "%s/pieces.tsv", dir);
			if (!is_regular_file(check) && source_library) {
				char lib_real[PATH_MAX];
				if (realpath(source_library, lib_real)) {
					char *d1 = dirname(lib_real);
					char *d2 = dirname(d1);
					snprintf(dir, sizeof(dir),
					    "%s/assets/panel", d2);
				}
			}
		}

		CC_SHA256_Init(&fp);
		if (load_pieces(dir, "", &pieces, &fp, err, err_cap) != 0) {
			piece_list_free(&pieces);
			objc_autoreleasePoolPop(pool);
			return -1;
		}
		snprintf(solid_dir, sizeof(solid_dir), "%s/solid", dir);
		if (load_pieces(solid_dir, "solid/", &pieces, &fp, err,
		    err_cap) != 0) {
			piece_list_free(&pieces);
			objc_autoreleasePoolPop(pool);
			return -1;
		}
		snprintf(menu_dir, sizeof(menu_dir), "%s/menu", dir);
		if (is_directory(menu_dir) &&
		    load_pieces(menu_dir, "menu/", &pieces, &fp, err,
		    err_cap) != 0) {
			piece_list_free(&pieces);
			objc_autoreleasePoolPop(pool);
			return -1;
		}
		if (!pieces.has_manifest) {
			piece_list_free(&pieces);
			objc_autoreleasePoolPop(pool);
			set_err(err, err_cap,
			    "missing panel assets; run make assets");
			return -1;
		}
		CC_SHA256_Final(digest, &fp);
		for (i = 0; i < sizeof(digest); i++)
			snprintf(hex + i * 2, 3, "%02x", digest[i]);
		if (snprintf(cached, sizeof(cached), "%s/panel-%s", out_dir,
		    hex) >= (int)sizeof(cached)) {
			piece_list_free(&pieces);
			objc_autoreleasePoolPop(pool);
			set_err(err, err_cap, "cached artwork path too long");
			return -1;
		}
		for (i = 0; i < pieces.count; i++) {
			char existing[PATH_MAX];
			unsigned char *ebuf = NULL;
			size_t elen = 0;
			if (snprintf(existing, sizeof(existing), "%s/%s",
			    cached, pieces.items[i].key) >=
			    (int)sizeof(existing) ||
			    read_file_bytes(existing, &ebuf, &elen) != 0 ||
			    elen != pieces.items[i].len ||
			    (elen && memcmp(ebuf, pieces.items[i].data,
			    elen) != 0)) {
				free(ebuf);
				complete = 0;
				break;
			}
			free(ebuf);
		}
		if (!complete) {
			char pattern[PATH_MAX], *temporary;
			if (snprintf(pattern, sizeof(pattern),
			    "%s.retired.XXXXXX", cached) >=
			    (int)sizeof(pattern) ||
			    !(temporary = mkdtemp(pattern))) {
				piece_list_free(&pieces);
				objc_autoreleasePoolPop(pool);
				set_err(err, err_cap,
				    "cannot create panel artwork cache "
				    "directory");
				return -1;
			}
			for (i = 0; i < pieces.count; i++) {
				char file[PATH_MAX], fcopy[PATH_MAX];
				if (snprintf(file, sizeof(file), "%s/%s",
				    temporary, pieces.items[i].key) >=
				    (int)sizeof(file)) {
					remove_tree(temporary);
					piece_list_free(&pieces);
					objc_autoreleasePoolPop(pool);
					set_err(err, err_cap,
					    "panel piece path too long");
					return -1;
				}
				snprintf(fcopy, sizeof(fcopy), "%s", file);
				if (mkdirs(dirname(fcopy)) != 0 ||
				    write_file_atomic(file,
				    pieces.items[i].data,
				    pieces.items[i].len) != 0) {
					remove_tree(temporary);
					piece_list_free(&pieces);
					objc_autoreleasePoolPop(pool);
					set_err(err, err_cap,
					    "cannot cache panel piece");
					return -1;
				}
			}
			if (cache_publish(temporary, cached) < 0) {
				int saved = errno;
				remove_tree(temporary);
				piece_list_free(&pieces);
				objc_autoreleasePoolPop(pool);
				set_err(err, err_cap,
				    "publish panel artwork: %s",
				    strerror(saved));
				return -1;
			}
		}
		piece_list_free(&pieces);
		MSG2(void, config, "setObject:forKey:", id, STR(cached), id,
		    STR("panelAssets"));
	}

	{
		id encoded = MSG3(id, CLS("NSJSONSerialization"),
		    "dataWithJSONObject:options:error:", id, config,
		    unsigned long, 1 /* NSJSONWritingPrettyPrinted */,
		    id *, NULL);
		const void *ebytes = encoded ? MSG(const void *, encoded,
		    "bytes") : NULL;
		size_t elen = encoded ? MSG(unsigned long, encoded,
		    "length") : 0;
		if (!encoded || write_file_atomic(target, ebytes, elen) != 0) {
			objc_autoreleasePoolPop(pool);
			set_err(err, err_cap,
			    "cannot write bar configuration");
			return -1;
		}
	}
	objc_autoreleasePoolPop(pool);
	return 0;
}

#ifndef MAK4_TITLE_CONTROLLER_TEST
/* Returns 1 on reply, 0 when no endpoint exists, -1 on delivery error. */
static int
send_control(const char *path, pid_t pid, const char *command,
    const char *argument, char *reply, size_t reply_cap, char *err,
    size_t err_cap)
{
	CFDataRef response = NULL;
	int result;
	CFIndex len;

	result = mak4_control_send_image(path, pid, command, argument,
	    &response);
	if (!result)
		return 0;
	if (result < 0) {
		set_err(err, err_cap,
		    "menu runtime delivery failed (%d); command was not "
		    "replayed", result);
		return -1;
	}
	len = response ? CFDataGetLength(response) : 0;
	if (reply && reply_cap) {
		size_t n = (size_t)len < reply_cap - 1 ? (size_t)len :
		    reply_cap - 1;
		if (n)
			memcpy(reply, CFDataGetBytePtr(response), n);
		reply[n] = '\0';
	}
	if (response)
		CFRelease(response);
	return 1;
}

#ifndef MAK4_STATUS_CAPABILITY
static int
excluded(id app)
{
	static id list;
	id bundle;

	if (!list) {
		const char *env = getenv("MAK4_MENU_EXCLUDE");
		id parts = MSG1(id, STR(env ? env : ""),
		    "componentsSeparatedByString:", id, STR(","));
		list = MSG(id, MSG1(id, CLS("NSSet"), "setWithArray:", id,
		    parts), "retain");
	}
	bundle = MSG(id, app, "bundleIdentifier");
	return bundle && MSG1(BOOL, list, "containsObject:", id, bundle);
}

static int
eligible(id app)
{
	long pol;

	if (excluded(app))
		return 0;
	pol = MSG(long, app, "activationPolicy");
	if (pol != 0 /* NSApplicationActivationPolicyRegular */) {
#ifdef MAK4_MENU_INCLUDE_ACCESSORY
		if (pol != 1 /* NSApplicationActivationPolicyAccessory */)
			return 0;
#else
		return 0;
#endif
	}
	return !MSG(BOOL, app, "isTerminated") &&
	    MSG(int, app, "processIdentifier") != getpid();
}

static int
loaded(pid_t pid)
{
	struct mak4_owner owner;

	return mak4_owner_read(state_dir, runtime_name, pid, &owner) ==
	    MAK4_OWNER_LOADED;
}
#endif

#ifdef MAK4_STATUS_CAPABILITY
static const int accessibility_ok = 0;
#else
static const int accessibility_ok = 1;
#endif

static int
unsent(struct mak4_owner *owner, const char *name, const char *command,
    int unloaded, const char *why)
{
	switch (mak4_owner_unsent(owner, command, unloaded, accessibility_ok)) {
	case MAK4_OWNER_NATIVE:
		printf("%s [%d]: PASS: already using native menu titles.\n",
		    name, owner->pid);
		return 1;
	case MAK4_OWNER_GONE:
		printf("%s [%d]: PASS: exited before the runtime command.\n",
		    name, owner->pid);
		return 1;
	case MAK4_OWNER_AX:
		printf("%s [%d]: PASS: native menu actions available through "
		    "accessibility; runtime unavailable: %s\n", name,
		    owner->pid, why);
		return 1;
	default:
		return 0;
	}
}

static int
apply(pid_t pid, const char *name, const char *command)
{
	struct mak4_owner owner;
	char record[PATH_MAX], selected[PATH_MAX], reply[4096], errbuf[512];
	const char *arg = !strcmp(command, "set") ? style_dir : "";
	int rc;

	mak4_owner_read(state_dir, runtime_name, pid, &owner);
	if (!owner.birth && owner.state != MAK4_OWNER_EXITED) {
		snprintf(errbuf, sizeof(errbuf),
		    "cannot identify menu-owner process");
		goto failed;
	}
	if (owner.state == MAK4_OWNER_EXITED &&
	    unsent(&owner, name, command, 0, ""))
		return 1;

	snprintf(record, sizeof(record), "%s/%d.loaded", state_dir, (int)pid);
	if (strcmp(command, "set") && strcmp(command, "inspect") &&
	    *owner.runtime)
		snprintf(selected, sizeof(selected), "%s", owner.runtime);
	else
		snprintf(selected, sizeof(selected), "%s", library_path);

#ifdef MAK4_STATUS_CAPABILITY
	if (!strcmp(command, "set")) {
		char service[256];
		const char *channel = getenv("MAK4_PANEL_CHANNEL");
		const char *selected_ptr = selected;
		kern_return_t offered;

		if (channel && *channel)
			snprintf(service, sizeof(service),
			    "org.mak4.panel.status-control.%s", channel);
		else
			snprintf(service, sizeof(service),
			    "org.mak4.panel.status-control");
		offered = mak4_status_offer(pid, service,
		    ^int(mach_port_t port, task_t task, int *owned) {
			char port_arg[32], oreply[4096], oerr[512];
			snprintf(port_arg, sizeof(port_arg), "%u",
			    (unsigned)port);
			if (mak4_inject_run_with_right(pid, selected_ptr,
			    "remote-capability", port_arg,
			    extension_token ? extension_token : "",
			    MAK4_MENU_ENTRY, task, port, owned, oreply,
			    sizeof(oreply), oerr, sizeof(oerr)) != 0) {
				fprintf(stderr, "%s [%d]: status capability: "
				    "%s\n", name, (int)pid, oerr);
				return *owned ? -1 : 0;
			}
			if (!strncmp(oreply, "PASS:", 5))
				return 1;
			fprintf(stderr, "%s [%d]: %s", name, (int)pid, oreply);
			return 0;
		});
		if (offered != KERN_SUCCESS &&
		    offered != BOOTSTRAP_UNKNOWN_SERVICE)
			fprintf(stderr,
			    "%s [%d]: status capability offer: %s (%d)\n",
			    name, (int)pid, mach_error_string(offered),
			    offered);
	}
#endif

	reply[0] = '\0';
	errbuf[0] = '\0';
	rc = send_control(selected, pid, command, arg, reply, sizeof(reply),
	    errbuf, sizeof(errbuf));
	if (rc < 0)
		goto failed;
	if (!rc) {
		if (!strcmp(command, "restore") &&
		    owner.state != MAK4_OWNER_LOADED &&
		    unsent(&owner, name, command, 0, ""))
			return 1;
		if (!strcmp(command, "set") || !strcmp(command, "inspect")) {
			char load_err[512] = "";
			int load_rc = mak4_inject_run(pid, selected, "", "",
			    extension_token ? extension_token : "", "", "", 0,
			    NULL, 0, load_err, sizeof(load_err));
			rc = send_control(selected, pid, command, arg, reply,
			    sizeof(reply), errbuf, sizeof(errbuf));
			if (rc < 0)
				goto failed;
			if (!rc) {
				if (load_rc != 0) {
					snprintf(errbuf, sizeof(errbuf), "%s",
					    load_err);
					goto failed;
				}
				if (mak4_inject_run(pid, selected, command,
				    arg, extension_token ? extension_token : "",
				    "", MAK4_MENU_ENTRY, 0, reply,
				    sizeof(reply), errbuf,
				    sizeof(errbuf)) != 0)
					goto failed;
			}
		} else {
			if (mak4_inject_run(pid, selected, command, "", "", "",
			    MAK4_MENU_ENTRY, !strcmp(command, "refresh"),
			    reply, sizeof(reply), errbuf, sizeof(errbuf)) != 0)
				goto failed;
		}
	}

	{
		int success = !strncmp(reply, "PASS:", 5);
		if (success && (!strcmp(command, "set") ||
		    !strcmp(command, "verify"))) {
			if (mak4_owner_write(state_dir, &owner, selected) < 0) {
				snprintf(errbuf, sizeof(errbuf),
				    "cannot record menu owner: %s",
				    strerror(errno));
				goto failed;
			}
		} else if (success && !strcmp(command, "restore")) {
			unlink(record);
		}
		printf("%s [%d]: %s", name, (int)pid, reply);
		fflush(stdout);
		return success;
	}

failed:
	{
		int unloaded = !strncmp(errbuf, "runtime unavailable:", 20);
		if (unsent(&owner, name, command, unloaded, errbuf))
			return 1;
		if (mak4_owner_wait_exit(pid)) {
			printf("%s [%d]: PASS: exited before the runtime "
			    "command.\n", name, (int)pid);
			return 1;
		}
		fprintf(stderr, "%s [%d]: %s\n", name, (int)pid, errbuf);
		return 0;
	}
}

#ifndef MAK4_STATUS_CAPABILITY
struct apply_task_ctx {
	pid_t pid;
	char *name;
};

static void
apply_set_async(void *ctx)
{
	struct apply_task_ctx *t = ctx;
	void *pool = objc_autoreleasePoolPush();

	apply(t->pid, t->name, "set");
	objc_autoreleasePoolPop(pool);
	free(t->name);
	free(t);
}

static void
forget_async(void *ctx)
{
	pid_t pid = (pid_t)(intptr_t)ctx;
	char record[PATH_MAX];

	mak4_inject_forget(pid);
	snprintf(record, sizeof(record), "%s/%d.loaded", state_dir, (int)pid);
	unlink(record);
}

static void
watcher_add_app(id app, int initial)
{
	pid_t pid;
	int added;

	if (!eligible(app))
		return;
	pid = MSG(int, app, "processIdentifier");
	added = mak4_owner_set_seen(&seen_owners, pid);
	if (added < 0)
		err(1, "menu owner set");
	if (added && !(initial && getenv("MAK4_MENU_INITIALIZED") &&
	    loaded(pid))) {
		id lname = MSG(id, app, "localizedName");
		const char *cname = lname ? MSG(const char *, lname,
		    "UTF8String") : "App";
		struct apply_task_ctx *t = malloc(sizeof(*t));
		if (!t)
			err(1, "menu owner task");
		t->pid = pid;
		t->name = strdup(cname ? cname : "App");
		if (!t->name)
			err(1, "menu owner name");
		dispatch_async_f(work_queue, t, apply_set_async);
	}
}

static void
watcher_launched(id self, SEL _cmd, id note)
{
	id info, app;
	(void)self;
	(void)_cmd;
	info = MSG(id, note, "userInfo");
	app = info ? MSG1(id, info, "objectForKey:", id,
	    STR("NSWorkspaceApplicationKey")) : nil;
	if (app)
		watcher_add_app(app, 0);
}

static void
watcher_terminated(id self, SEL _cmd, id note)
{
	id info, app;
	pid_t pid;
	(void)self;
	(void)_cmd;
	info = MSG(id, note, "userInfo");
	app = info ? MSG1(id, info, "objectForKey:", id,
	    STR("NSWorkspaceApplicationKey")) : nil;
	if (!app)
		return;
	pid = MSG(int, app, "processIdentifier");
	if (!mak4_owner_set_remove(&seen_owners, pid))
		return;
	dispatch_async_f(work_queue, (void *)(intptr_t)pid, forget_async);
}

static id
start_watcher(void)
{
	Class cls = objc_allocateClassPair(objc_getClass("NSObject"),
	    "MAK4MenuOwnerWatcher", 0);
	id watcher, ws, center, apps;
	unsigned long count, i;

	if (!cls)
		cls = objc_getClass("MAK4MenuOwnerWatcher");
	else {
		class_addMethod(cls, sel_registerName("launched:"),
		    (IMP)watcher_launched, "v@:@");
		class_addMethod(cls, sel_registerName("terminated:"),
		    (IMP)watcher_terminated, "v@:@");
		objc_registerClassPair(cls);
	}
	watcher = MSG(id, MSG(id, (id)cls, "alloc"), "init");
	ws = MSG(id, CLS("NSWorkspace"), "sharedWorkspace");
	center = MSG(id, ws, "notificationCenter");
	MSG4(void, center, "addObserver:selector:name:object:", id, watcher,
	    SEL, sel_registerName("launched:"), id,
	    STR("NSWorkspaceDidLaunchApplicationNotification"), id, nil);
	MSG4(void, center, "addObserver:selector:name:object:", id, watcher,
	    SEL, sel_registerName("terminated:"), id,
	    STR("NSWorkspaceDidTerminateApplicationNotification"), id, nil);
	apps = MSG(id, ws, "runningApplications");
	count = MSG(unsigned long, apps, "count");
	for (i = 0; i < count; i++)
		watcher_add_app(MSG1(id, apps, "objectAtIndex:", unsigned long,
		    i), 1);
	return watcher;
}

struct batch_target {
	pid_t pid;
	char *name;
};

struct batch_ctx {
	struct batch_target *targets;
	const char *command;
	unsigned failures;
};

static void
apply_batch_one(void *context, size_t idx)
{
	struct batch_ctx *ctx = context;
	void *pool = objc_autoreleasePoolPush();

	if (!apply(ctx->targets[idx].pid, ctx->targets[idx].name,
	    ctx->command))
		__atomic_add_fetch(&ctx->failures, 1, __ATOMIC_RELAXED);
	objc_autoreleasePoolPop(pool);
}
#endif

int
main(int argc, char **argv)
{
	void *pool = objc_autoreleasePoolPush();
	const char *verb, *command;
	char source[PATH_MAX], errbuf[512];
	char hex[65];
	unsigned char *bytes = NULL;
	size_t blen = 0;
	unsigned char digest[CC_SHA256_DIGEST_LENGTH];
	id tmpdir;
	const char *tmp_cstr;
	int supported, i, status = 0;

	if (argc < 3) {
#ifdef MAK4_MENU_SUPPORT_REFRESH
		fprintf(stderr,
		    "usage: %s ROOT on|off|status|refresh|inspect "
		    "(--pid PID | --pids PID... | APP...)\n", runtime_name);
#else
		fprintf(stderr,
		    "usage: %s ROOT on|off|status|watch "
		    "[--pid PID | --pids PID... | APP...]\n", runtime_name);
#endif
		objc_autoreleasePoolPop(pool);
		return 2;
	}

	verb = argv[2];
#ifdef MAK4_MENU_SUPPORT_REFRESH
	supported = !strcmp(verb, "on") || !strcmp(verb, "off") ||
	    !strcmp(verb, "status") || !strcmp(verb, "refresh") ||
	    !strcmp(verb, "inspect");
	if (argc < 4) {
		fprintf(stderr, "%s: an explicit status owner is required\n",
		    runtime_name);
		objc_autoreleasePoolPop(pool);
		return 1;
	}
#else
	supported = !strcmp(verb, "on") || !strcmp(verb, "off") ||
	    !strcmp(verb, "status") || !strcmp(verb, "watch");
#endif
	if (!supported) {
		fprintf(stderr, "%s: unknown command\n", runtime_name);
		objc_autoreleasePoolPop(pool);
		return 1;
	}

	tmpdir = NSTemporaryDirectory();
	tmp_cstr = tmpdir ? MSG(const char *, tmpdir, "UTF8String") : "/tmp/";
	if (snprintf(state_dir, sizeof(state_dir), "%smak4/%s", tmp_cstr,
	    MAK4_MENU_STATE) >= (int)sizeof(state_dir) ||
	    mkdirs(state_dir) != 0) {
		fprintf(stderr, "%s: cannot create state directory\n",
		    runtime_name);
		objc_autoreleasePoolPop(pool);
		return 1;
	}

	if (snprintf(source, sizeof(source), "%s/build/%s.dylib", argv[1],
	    runtime_name) >= (int)sizeof(source) ||
	    read_file_bytes(source, &bytes, &blen) != 0) {
		fprintf(stderr, "%s: %s.dylib is missing; run make\n",
		    runtime_name, runtime_name);
		objc_autoreleasePoolPop(pool);
		return 1;
	}
	CC_SHA256(bytes, (CC_LONG)blen, digest);
	free(bytes);
	for (i = 0; i < (int)sizeof(digest); i++)
		snprintf(hex + i * 2, 3, "%02x", digest[i]);
	if (snprintf(library_path, sizeof(library_path), "%s/%s-%s.dylib",
	    state_dir, runtime_name, hex) >= (int)sizeof(library_path)) {
		fprintf(stderr, "%s: runtime path too long\n", runtime_name);
		objc_autoreleasePoolPop(pool);
		return 1;
	}
	if (!is_regular_file(library_path) &&
	    copy_file_overwrite(source, library_path, 0755) != 0) {
		fprintf(stderr, "%s: cannot stage %s: %s\n", runtime_name,
		    library_path, strerror(errno));
		objc_autoreleasePoolPop(pool);
		return 1;
	}

	if (!strcmp(verb, "on") || !strcmp(verb, "watch") ||
	    !strcmp(verb, "inspect")) {
		if (strcmp(verb, "inspect")) {
			snprintf(style_dir, sizeof(style_dir), "%s",
			    state_dir);
			if (mak4_title_copy_style(argv[1], source, style_dir,
			    MAK4_MENU_STYLE, MAK4_MENU_STYLE_FILE, errbuf,
			    sizeof(errbuf)) != 0) {
				fprintf(stderr, "%s: %s\n", runtime_name,
				    errbuf);
				objc_autoreleasePoolPop(pool);
				return 1;
			}
		}
		extension_token = sandbox_extension_issue_file(
		    "com.apple.app-sandbox.read", state_dir, 0);
		if (!extension_token) {
			fprintf(stderr,
			    "%s: cannot issue sandbox read extension\n",
			    runtime_name);
			objc_autoreleasePoolPop(pool);
			return 1;
		}
	}

	command = !strcmp(verb, "on") ? "set" :
	    !strcmp(verb, "off") ? "restore" :
	    !strcmp(verb, "refresh") ? "refresh" :
	    !strcmp(verb, "inspect") ? "inspect" : "verify";

#ifndef MAK4_STATUS_CAPABILITY
	if (!strcmp(verb, "watch")) {
		id watcher, loop;
		dispatch_queue_attr_t attr;

		if (argc != 3) {
			fprintf(stderr,
			    "%s: watch observes all regular GUI app launches; "
			    "no app arguments\n", runtime_name);
			objc_autoreleasePoolPop(pool);
			return 1;
		}
		attr = dispatch_queue_attr_make_with_qos_class(
		    DISPATCH_QUEUE_SERIAL, QOS_CLASS_UTILITY, 0);
		work_queue = dispatch_queue_create("org.mak4.menu-titles",
		    attr);
		watcher = start_watcher();
		puts("Watching menu owners; no idle polling. Stop this "
		    "watcher before turning titles off.");
		fflush(stdout);
		CFRunLoopPerformBlock(CFRunLoopGetCurrent(),
		    kCFRunLoopCommonModes, ^{ mak4_panel_ready(); });
		loop = MSG(id, CLS("NSRunLoop"), "currentRunLoop");
		MSG(void, loop, "run");
		(void)watcher;
		objc_autoreleasePoolPop(pool);
		return 0;
	}
#endif

	if (argc >= 4 && (!strcmp(argv[3], "--pids") ||
	    !strcmp(argv[3], "--pid"))) {
		int failed;
		if (!strcmp(argv[3], "--pid") && argc != 5) {
			fprintf(stderr, "%s: one PID is required\n",
			    runtime_name);
			objc_autoreleasePoolPop(pool);
			return 1;
		}
		failed = mak4_owner_batch(argc - 4,
		    (const char *const *)(argv + 4), ^int(int pid) {
			void *inner = objc_autoreleasePoolPush();
			int ok = apply(pid, "App", command);
			objc_autoreleasePoolPop(inner);
			return ok;
		});
		if (failed < 0) {
			fprintf(stderr, "%s: invalid PID list\n", runtime_name);
			objc_autoreleasePoolPop(pool);
			return 1;
		}
		objc_autoreleasePoolPop(pool);
		return failed ? 1 : 0;
	}

#ifdef MAK4_STATUS_CAPABILITY
	fprintf(stderr, "%s: status runtime requires --pid or --pids\n",
	    runtime_name);
	status = 1;
#else
	{
		id ws = MSG(id, CLS("NSWorkspace"), "sharedWorkspace");
		id apps = MSG(id, ws, "runningApplications");
		unsigned long total = MSG(unsigned long, apps, "count");
		struct batch_target *targets = calloc(total ? total : 1,
		    sizeof(*targets));
		size_t count = 0;
		unsigned long idx;

		if (!targets) {
			fprintf(stderr, "%s: out of memory\n", runtime_name);
			objc_autoreleasePoolPop(pool);
			return 1;
		}
		for (idx = 0; idx < total; idx++) {
			id app = MSG1(id, apps, "objectAtIndex:",
			    unsigned long, idx);
			int matches = argc == 3;

			if (!eligible(app))
				continue;
			for (i = 3; i < argc && !matches; i++) {
				id lname = MSG(id, app, "localizedName");
				id url = MSG(id, app, "executableURL");
				id last = url ? MSG(id, url,
				    "lastPathComponent") : nil;
				const char *ln = lname ? MSG(const char *,
				    lname, "UTF8String") : NULL;
				const char *ex = last ? MSG(const char *, last,
				    "UTF8String") : NULL;
				if ((ln && !strcmp(ln, argv[i])) ||
				    (ex && !strcmp(ex, argv[i])))
					matches = 1;
			}
			if (matches) {
				id lname = MSG(id, app, "localizedName");
				const char *cname = lname ? MSG(const char *,
				    lname, "UTF8String") : "App";
				targets[count].pid = MSG(int, app,
				    "processIdentifier");
				targets[count].name = strdup(cname ? cname :
				    "App");
				count++;
			}
		}
		if (!count) {
			free(targets);
			fprintf(stderr, "%s: no matching menu owners\n",
			    runtime_name);
			objc_autoreleasePoolPop(pool);
			return 1;
		}
		{
			struct batch_ctx ctx = { targets, command, 0 };
			dispatch_apply_f(count,
			    dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,
			    0), &ctx, apply_batch_one);
			printf("%zu apps checked, %u unavailable.\n", count,
			    ctx.failures);
			status = ctx.failures ? 1 : 0;
		}
		for (idx = 0; idx < count; idx++)
			free(targets[idx].name);
		free(targets);
	}
#endif

	objc_autoreleasePoolPop(pool);
	return status;
}
#endif
