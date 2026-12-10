#define _DARWIN_C_SOURCE

#include <CoreFoundation/CoreFoundation.h>
#include <CoreServices/CoreServices.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <sys/types.h>
#include <sys/wait.h>

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "asset-path.h"
#include "util.h"
#include "command.h"
#include "theme.h"

enum {
	THEME_INVALID,
	THEME_APPLIED,
	THEME_PARTIAL,
	THEME_NONE
};

enum {
	THEME_PREPARE = 1,
	THEME_UPDATE
};

struct theme_entry {
	char *target, *image, *dir;
	unsigned app : 1;
	int step, result;
	pid_t pid;
};

struct theme_backup {
	char *dir, *target;
	int state;
};

struct theme {
	const char *root, *verb;
	char *table, *state, *core, *appcore;
	struct theme_entry *entries;
	size_t nentries, entry_cap;
	struct theme_backup *backups;
	size_t nbackups, backup_cap;
};

struct theme_tile {
	char *name, *after;
	const char *dir;
	size_t order;
};

struct theme_conflict {
	const char *dir;
	struct vec names, owners;
};

static int
manifest_exists(const char *dir)
{
	char path[PATH_MAX];

	snprintf(path, sizeof(path), "%s/manifest.tsv", dir);
	return file_exists(path);
}

static const char *
theme_image_label(const char *image, const char *root)
{
	const char *at = strstr(image, "/assets/icons/");
	size_t len = strlen(root);

	if (at)
		return at + 14;
	if (!strncmp(image, root, len) && image[len] == '/')
		return image + len + 1;
	return image;
}

static char *
theme_resolve_table(const char *root)
{
	char theme_name[256] = "";

	if (!mak4_kde_resolve_setting("MAK4_ICON_THEME", "kdeglobals][Icons",
	                              "Theme", "", theme_name,
	                              sizeof(theme_name)) ||
	    !*theme_name)
		mak4_kde_resolve_setting("MAK4_THEME", "plasmarc][Theme",
		                         "name", "oxygen", theme_name,
		                         sizeof(theme_name));
	return mak4_resolve_icon_table(root, theme_name, NULL, 0);
}

static int
theme_resolve_host(char *target, size_t tsz, char *image, size_t isz)
{
	char model[128], uti[256];
	size_t len = sizeof(model);
	CFStringRef cf_model, cf_uti;
	int laptop, ok = 0;

	if (sysctlbyname("hw.model", model, &len, NULL, 0) < 0 || !model[0])
		return 0;
	model[sizeof(model) - 1] = '\0';
	cf_model =
		CFStringCreateWithCString(NULL, model, kCFStringEncodingUTF8);
	if (!cf_model)
		return 0;
	cf_uti = UTTypeCreatePreferredIdentifierForTag(
		CFSTR("com.apple.device-model-code"), cf_model, NULL);
	if (cf_uti &&
	    CFStringGetCString(cf_uti, uti, sizeof(uti),
	                       kCFStringEncodingUTF8) &&
	    uti[0]) {
		laptop = UTTypeConformsTo(cf_uti,
		                          CFSTR("com.apple.mac.laptop")) ||
		         strstr(model, "Book") != NULL;
		snprintf(target, tsz, "type:%s", uti);
		snprintf(image, isz, "%s",
		         laptop ? "devices/computer-laptop" :
		                  "devices/computer");
		ok = 1;
	}
	if (cf_uti)
		CFRelease(cf_uti);
	CFRelease(cf_model);
	return ok;
}

static char *
theme_line(const char *path, int number)
{
	char *line = mak4_read_line(path, number);

	return line ? line : copy_string("");
}

static char *
theme_slug(const char *target)
{
	char *copy, *p, *q;
	size_t length;

	copy = copy_string(!strcmp(target, "/") ? "root" : target);
	if ((p = strstr(copy, "/Applications/")))
		memmove(p, p + 14, strlen(p + 14) + 1);
	length = strlen(copy);
	if (length >= 4 && !strcmp(copy + length - 4, ".app"))
		copy[length - 4] = '\0';
	for (p = copy; *p; p++)
		if (!isalnum((unsigned char)*p) && !strchr("._-", *p))
			*p = '-';
	for (q = copy; *q == '-'; q++)
		;
	memmove(copy, q, strlen(q) + 1);
	return copy;
}

static void
theme_load_table(struct theme *theme, const char *table_path, int argc,
                 char **argv)
{
	struct theme_entry *entry;
	FILE *file;
	char *line = NULL, *kind, *target, *image, *end, *slug;
	char rel[PATH_MAX], buf[PATH_MAX], host_target[300], host_image[64];
	size_t capacity = 0;
	int i;

	if (!(file = fopen(table_path, "r")))
		die("open %s:", table_path);
	while (getline(&line, &capacity, file) >= 0) {
		kind = line;
		if (*kind == '#' || *kind == '\n' || !*kind)
			continue;
		if (!(target = strchr(kind, '\t')) ||
		    !(image = strchr(target + 1, '\t')))
			die("malformed theme entry in %s", table_path);
		*target++ = *image++ = '\0';
		if ((end = strpbrk(image, "\t\r\n")))
			*end = '\0';
		if (strcmp(kind, "app") && strcmp(kind, "place"))
			die("unknown theme entry kind: %s", kind);
		if (!*target || !*image)
			die("empty theme target or image in %s", table_path);
		if (!strcmp(kind, "place") && !strcmp(target, "host")) {
			if (!theme_resolve_host(
				    host_target, sizeof(host_target),
				    host_image, sizeof(host_image)))
				continue;
			target = host_target;
			if (!strcmp(image, "auto"))
				image = host_image;
		}
		for (i = 0;
		     i < argc && (!*argv[i] || !strstr(target, argv[i])); i++)
			;
		if (argc && i == argc)
			continue;
		if (theme->nentries == theme->entry_cap) {
			theme->entry_cap =
				theme->entry_cap ? theme->entry_cap * 2 : 16;
			theme->entries =
				erealloc(theme->entries,
				         theme->entry_cap * sizeof(*entry));
		}
		entry = &theme->entries[theme->nentries++];
		memset(entry, 0, sizeof(*entry));
		entry->app = !strcmp(kind, "app");
		entry->target = copy_string(target);
		if (snprintf(rel, sizeof(rel), "icons/%s", image) > 0 &&
		    mak4_asset_dir(theme->root, rel, buf, sizeof(buf)))
			entry->image = copy_string(buf);
		else
			entry->image = pathf("%s/assets/icons/%s", theme->root,
			                     image);
		slug = theme_slug(target);
		entry->dir = pathf("%s/%s", theme->state, slug);
		free(slug);
	}
	if (ferror(file))
		die("read %s:", table_path);
	free(line);
	fclose(file);
}

static void
theme_entries(struct theme *theme, int argc, char **argv)
{
	const char *cfg, *home;
	char overlay[PATH_MAX] = "";

	theme_load_table(theme, theme->table, argc, argv);
	if ((cfg = getenv("MAK4_CONFIG_DIR")) && *cfg)
		snprintf(overlay, sizeof(overlay), "%s/icons.tsv", cfg);
	else if ((home = getenv("HOME")) && *home)
		snprintf(overlay, sizeof(overlay),
		         "%s/Library/Application Support/mak4/icons.tsv",
		         home);
	if (overlay[0] && strcmp(overlay, theme->table) &&
	    file_exists(overlay))
		theme_load_table(theme, overlay, argc, argv);
}

static void
theme_backup_add(struct theme *theme, const char *dir)
{
	struct theme_backup *backup;
	char path[PATH_MAX], *target;
	size_t i;

	for (i = 0; i < theme->nbackups; i++)
		if (!strcmp(theme->backups[i].dir, dir))
			return;
	if (!manifest_exists(dir))
		return;
	if (theme->nbackups == theme->backup_cap) {
		theme->backup_cap =
			theme->backup_cap ? theme->backup_cap * 2 : 16;
		theme->backups = erealloc(theme->backups,
		                          theme->backup_cap * sizeof(*backup));
	}
	backup = &theme->backups[theme->nbackups++];
	memset(backup, 0, sizeof(*backup));
	backup->dir = copy_string(dir);
	snprintf(path, sizeof(path), "%s/fit.txt", dir);
	if (file_exists(path)) {
		backup->target = theme_line(path, 3);
		if (!*backup->target) {
			free(backup->target);
			backup->target = copy_string("folder");
		}
		return;
	}
	snprintf(path, sizeof(path), "%s/app.txt", dir);
	if (file_exists(path)) {
		target = theme_line(path, 1);
		backup->target = pathf("app:%s", target);
		free(target);
	}
}

static void
theme_collect_backups(struct theme *theme, const char *directory)
{
	DIR *dir = opendir(directory);
	struct dirent *entry;
	struct vec names = { 0 };
	char path[PATH_MAX];
	size_t i;

	if (!dir) {
		if (errno == ENOENT)
			return;
		die("open directory %s:", directory);
	}
	while ((entry = readdir(dir)))
		if (entry->d_name[0] != '.')
			vpush(&names, entry->d_name);
	closedir(dir);
	if (names.n)
		qsort(names.v, names.n, sizeof(*names.v), mak4_name_cmp);
	for (i = 0; i < names.n; i++) {
		snprintf(path, sizeof(path), "%s/%s", directory, names.v[i]);
		theme_backup_add(theme, path);
	}
	vfree(&names);
}

static int
theme_state(struct theme *theme, const char *dir)
{
	size_t i;

	for (i = 0; i < theme->nbackups; i++)
		if (!strcmp(theme->backups[i].dir, dir))
			return theme->backups[i].state;
	return THEME_INVALID;
}

static void
theme_load_backups(struct theme *theme, int all)
{
	struct vec args = { 0 };
	char dir[PATH_MAX], legacy[PATH_MAX];
	char *output, *line, *save = NULL, *tab;
	size_t i;
	int state;

	if (mak4_backups_dir(theme->root, dir, sizeof(dir)))
		theme_collect_backups(theme, dir);
	else
		dir[0] = '\0';
	if (snprintf(legacy, sizeof(legacy), "%s/backups", theme->root) <
	            (int)sizeof(legacy) &&
	    strcmp(legacy, dir))
		theme_collect_backups(theme, legacy);
	if (all)
		theme_collect_backups(theme, theme->state);
	else
		for (i = 0; i < theme->nentries; i++)
			theme_backup_add(theme, theme->entries[i].dir);
	if (!theme->nbackups)
		return;
	vpush(&args, theme->core);
	vpush(&args, "status");
	for (i = 0; i < theme->nbackups; i++) {
		theme->backups[i].state = THEME_INVALID;
		vpush(&args, theme->backups[i].dir);
	}
	if (capture3(vargv(&args), 0, 0, &output))
		die("could not inspect theme backups");
	vfree(&args);
	for (line = strtok_r(output, "\n", &save); line;
	     line = strtok_r(NULL, "\n", &save)) {
		if (!(tab = strchr(line, '\t')))
			die("malformed theme backup status");
		*tab++ = '\0';
		state = !strcmp(line, "applied") ? THEME_APPLIED :
		        !strcmp(line, "partial") ? THEME_PARTIAL :
		        !strcmp(line, "none")    ? THEME_NONE :
		                                   THEME_INVALID;
		for (i = 0; i < theme->nbackups; i++)
			if (!strcmp(theme->backups[i].dir, tab)) {
				theme->backups[i].state = state;
				break;
			}
	}
	free(output);
}

static const char *
theme_foreign(struct theme *theme, const char *target)
{
	size_t i, length = strlen(theme->state);
	struct theme_backup *backup;

	for (i = 0; i < theme->nbackups; i++) {
		backup = &theme->backups[i];
		if (!strncmp(backup->dir, theme->state, length) &&
		    backup->dir[length] == '/')
			continue;
		if (backup->state == THEME_APPLIED && backup->target &&
		    !strcmp(backup->target, target))
			return backup->dir;
	}
	return NULL;
}

/* MAK4_TIMING=1: milliseconds since the theme command began, per step. */
static void
theme_step(const char *name)
{
	static struct timespec start;
	struct timespec now;

	clock_gettime(CLOCK_MONOTONIC, &now);
	if (!start.tv_sec)
		start = now;
	if (mak4_env_on("MAK4_TIMING"))
		fprintf(stderr, "icon theme %6.1f ms %s\n",
		        (now.tv_sec - start.tv_sec) * 1e3 +
		                (now.tv_nsec - start.tv_nsec) / 1e6,
		        name);
}

static int
theme_newer(const char *path, const struct timespec *time)
{
	struct stat st;
	DIR *dir;
	struct dirent *item;
	char child[PATH_MAX];
	int newer = 0;

	if (lstat(path, &st) < 0)
		die("stat %s:", path);
	if (!S_ISDIR(st.st_mode))
		return S_ISREG(st.st_mode) &&
		       (st.st_mtimespec.tv_sec > time->tv_sec ||
		        (st.st_mtimespec.tv_sec == time->tv_sec &&
		         st.st_mtimespec.tv_nsec > time->tv_nsec));
	if (!(dir = opendir(path)))
		die("open directory %s:", path);
	while (!newer && (item = readdir(dir))) {
		if (!strcmp(item->d_name, ".") || !strcmp(item->d_name, ".."))
			continue;
		snprintf(child, sizeof(child), "%s/%s", path, item->d_name);
		newer = theme_newer(child, time);
	}
	closedir(dir);
	return newer;
}

static size_t
theme_bitmap_count(const char *dir)
{
	FILE *file;
	char path[PATH_MAX];
	size_t count = 0;
	int c;

	snprintf(path, sizeof(path), "%s/manifest.tsv", dir);
	if (!(file = fopen(path, "r")))
		die("open %s:", path);
	while ((c = fgetc(file)) != EOF)
		count += c == '\n';
	if (ferror(file))
		die("read theme manifest:");
	fclose(file);
	return count;
}

static int
theme_tile_compare(const void *a, const void *b)
{
	const struct theme_tile *left = a, *right = b;
	int difference = strcmp(left->name, right->name);

	return difference ? difference :
	                    (left->order > right->order) -
	                            (left->order < right->order);
}

static int
vec_has(const struct vec *v, const char *s)
{
	size_t i;

	for (i = 0; i < v->n; i++)
		if (!strcmp(v->v[i], s))
			return 1;
	return 0;
}

static int
elevate1(char *const argv[])
{
	return elevate_run(argv, 1);
}

static int
run_core(const char *core, const char *verb, const char *first,
         struct vec *rest, int (*fn)(char *const *))
{
	struct vec args = { 0 };
	int rc;

	vpush(&args, core);
	vpush(&args, verb);
	if (first)
		vpush(&args, first);
	vpushv(&args, (int)rest->n, rest->v);
	rc = fn(vargv(&args));
	vfree(&args);
	return rc;
}

static void
theme_resolve(struct theme *theme, struct vec *pending)
{
	struct vec dirs = { 0 };
	struct theme_tile *tiles = NULL, *tile, *owner = NULL;
	struct theme_conflict *conflicts = NULL, *conflict;
	FILE *file;
	char path[PATH_MAX], *line = NULL, *name, *after;
	size_t ntiles = 0, tile_cap = 0, nconflicts = 0, conflict_cap = 0;
	size_t capacity = 0, i, j;

	/*
	 * States come from theme_apply's load; the store has not changed
	 * since. Backups prepared since have no state and arrive in PENDING.
	 */
	theme_collect_backups(theme, theme->state);
	for (i = 0; i < theme->nbackups; i++)
		if ((theme->backups[i].state == THEME_APPLIED ||
		     theme->backups[i].state == THEME_PARTIAL) &&
		    !vec_has(pending, theme->backups[i].dir))
			vpush(&dirs, theme->backups[i].dir);
	vpushv(&dirs, (int)pending->n, pending->v);
	for (i = 0; i < dirs.n; i++) {
		snprintf(path, sizeof(path), "%s/manifest.tsv", dirs.v[i]);
		if (!(file = fopen(path, "r")))
			die("open %s:", path);
		while (getline(&line, &capacity, file) >= 0) {
			const char *sep = " \t\r\n";

			name = strtok(line, sep);
			if (!name || !strtok(NULL, sep) ||
			    !(after = strtok(NULL, sep)))
				die("malformed icon manifest in %s",
				    dirs.v[i]);
			if (ntiles == tile_cap) {
				tile_cap = tile_cap ? tile_cap * 2 : 64;
				tiles = erealloc(tiles,
				                 tile_cap * sizeof(*tile));
			}
			tile = &tiles[ntiles++];
			tile->name = copy_string(name);
			tile->after = copy_string(after);
			tile->dir = dirs.v[i];
			tile->order = i;
		}
		if (ferror(file))
			die("read icon manifest:");
		fclose(file);
	}
	free(line);
	if (ntiles)
		qsort(tiles, ntiles, sizeof(*tiles), theme_tile_compare);
	for (i = 0; i < ntiles; i++) {
		tile = &tiles[i];
		if (!owner || strcmp(owner->name, tile->name)) {
			owner = tile;
			continue;
		}
		if (!strcmp(owner->dir, tile->dir) ||
		    !strcmp(owner->after, tile->after))
			continue;
		for (j = 0;
		     j < nconflicts && strcmp(conflicts[j].dir, tile->dir);
		     j++)
			;
		if (j == nconflicts) {
			if (nconflicts == conflict_cap) {
				conflict_cap =
					conflict_cap ? conflict_cap * 2 : 8;
				conflicts = erealloc(
					conflicts,
					conflict_cap * sizeof(*conflict));
			}
			memset(&conflicts[j], 0, sizeof(*conflict));
			conflicts[j].dir = tile->dir;
			nconflicts++;
		}
		conflict = &conflicts[j];
		if (!vec_has(&conflict->names, tile->name))
			vpush(&conflict->names, tile->name);
		vpush(&conflict->owners, strrchr(owner->dir, '/') + 1);
	}
	for (i = 0; i < nconflicts; i++) {
		conflict = &conflicts[i];
		if (run_core(theme->core, "forget", conflict->dir,
		             &conflict->names, run_inherit))
			die("could not resolve shared theme bitmaps");
		printf("shared: %s gives %zu bitmap(s) to ",
		       strrchr(conflict->dir, '/') + 1, conflict->names.n);
		qsort(conflict->owners.v, conflict->owners.n,
		      sizeof(*conflict->owners.v), mak4_name_cmp);
		for (j = 0; j < conflict->owners.n; j++)
			if (!j || strcmp(conflict->owners.v[j],
			                 conflict->owners.v[j - 1]))
				printf("%s ", conflict->owners.v[j]);
		putchar('\n');
		vfree(&conflict->names);
		vfree(&conflict->owners);
	}
	for (i = 0; i < ntiles; i++)
		free(tiles[i].name), free(tiles[i].after);
	free(tiles);
	free(conflicts);
	vfree(&dirs);
}

static pid_t
theme_prepare(struct theme *theme, struct theme_entry *entry)
{
	if (entry->step == THEME_UPDATE)
		return spawn_exec(
			(char *[]){ theme->core, "update", entry->dir, NULL },
			-2, -1);
	if (entry->app)
		return spawn_exec((char *[]){ theme->appcore, "prepare",
		                              entry->target, entry->image,
		                              entry->dir, "match", NULL },
		                  -2, -1);
	return spawn_exec((char *[]){ theme->core, "prepare", entry->image,
	                              entry->dir, "match", entry->target,
	                              NULL },
	                  -2, -1);
}

static size_t
cpu_workers(size_t limit)
{
	long cpus = sysconf(_SC_NPROCESSORS_ONLN);
	size_t n = cpus > 0 ? (size_t)cpus : 1;

	return limit && n > limit ? limit : n;
}

static int
theme_wait_one(struct theme *theme)
{
	int status;
	pid_t pid;
	size_t i;

	do {
		pid = waitpid(-1, &status, 0);
	} while (pid < 0 && errno == EINTR);
	if (pid <= 0)
		return 0;
	for (i = 0; i < theme->nentries; i++) {
		if (theme->entries[i].pid == pid) {
			theme->entries[i].result =
				WIFEXITED(status) ? WEXITSTATUS(status) :
						    128 + WTERMSIG(status);
			theme->entries[i].pid = 0;
			return 1;
		}
	}
	return 1;
}

static void
theme_update_cached(struct theme *theme, struct vec *dirs)
{
	struct vec args = { 0 };
	size_t i, j, workers;
	pid_t *children;
	int failed = 0;

	if (!dirs->n)
		return;
	workers = cpu_workers(dirs->n);
	children = ecalloc(workers ? workers : 1, sizeof(*children));

	for (i = 0; i < workers; i++) {
		vpush(&args, theme->core);
		vpush(&args, "update-cached");
		for (j = i; j < dirs->n; j += workers)
			vpush(&args, dirs->v[j]);
		children[i] = spawn_exec(vargv(&args), -2, -1);
		vfree(&args);
	}
	for (i = 0; i < workers; i++)
		if (wait_status(children[i]))
			failed = 1;
	free(children);
	if (failed)
		die("covering cached icon variants failed");
}

static int
theme_apply_once(char *const argv[])
{
	pid_t pid;
	int fd;

	fflush(NULL);
	if ((pid = fork()) < 0)
		die("fork:");
	if (!pid) {
		if ((fd = open("/dev/null", O_WRONLY)) < 0 ||
		    dup2(fd, 1) < 0 || dup2(fd, 2) < 0)
			_exit(127);
		close(fd);
		_exit(elevate_run(argv, 1));
	}
	return wait_status(pid);
}

static int
theme_write(struct theme *theme, struct vec *dirs)
{
	size_t i;
	int rc, bad = 0;

	if (!dirs->n) {
		puts("Nothing to apply.");
		return 0;
	}
	if (mak4_env_on("DRY_RUN")) {
		for (i = 0; i < dirs->n; i++)
			if (run_null((char *[]){ theme->core, "check-size",
			                         dirs->v[i], NULL })) {
				fprintf(stderr, "FAIL size audit: %s\n",
				        dirs->v[i]);
				bad++;
			}
		printf("Dry run: %zu of %zu prepared targets pass the size "
		       "audit.\n",
		       dirs->n - bad, dirs->n);
		return bad ? 1 : 0;
	}
	if (elevate_once() ||
	    run_core(theme->core, "expand", NULL, dirs, run_null))
		return 1;
	/* As the user: replacements become tagged plain files apply clones. */
	if ((rc = run_core(theme->core, "apply", NULL, dirs,
	                   theme_apply_once))) {
		theme_update_cached(theme, dirs);
		rc = run_core(theme->core, "apply", NULL, dirs, elevate1);
	}
	if (!rc)
		printf("Applied %zu targets.\n", dirs->n);
	return rc;
}

static int
theme_start_entry(struct theme *theme, struct theme_entry *entry,
                  size_t *skipped, int *failed)
{
	struct stat fit;
	char path[PATH_MAX], real[PATH_MAX], target[PATH_MAX];
	char resolved[PATH_MAX], *stored;
	const char *foreign;
	int has;

	entry->result = -1;
	if (!dir_exists(entry->image)) {
		fprintf(stderr, "skip %s: missing %s (run mak4 -t)\n",
		        entry->target, entry->image);
		return (*failed)++, 0;
	}
	if (entry->app && !dir_exists(entry->target)) {
		printf("skip %s: not installed\n", entry->target);
		return (*skipped)++, 0;
	}
	if (entry->app) {
		if (!realpath(entry->target, real))
			die("resolve %s:", entry->target);
		snprintf(target, sizeof(target), "app:%s", real);
	} else {
		snprintf(target, sizeof(target), "%s", entry->target);
	}
	if ((foreign = theme_foreign(theme, target))) {
		printf("keep %s: already themed by %s\n", entry->target,
		       foreign);
		return (*skipped)++, 0;
	}
	if ((has = dir_exists(entry->dir))) {
		snprintf(path, sizeof(path), "%s/fit.txt", entry->dir);
		stored = theme_line(path, 2);
		snprintf(resolved, sizeof(resolved), "%s%s%s",
		         *stored == '/' ? "" : theme->root,
		         *stored == '/' ? "" : "/", stored);
		free(stored);
		if (stat(path, &fit) < 0)
			memset(&fit, 0, sizeof(fit));
		if (strcmp(resolved, entry->image) ||
		    theme_newer(entry->image, &fit.st_mtimespec)) {
			if (theme_state(theme, entry->dir) == THEME_NONE) {
				remove_tree(entry->dir);
				has = 0;
			} else {
				fprintf(stderr,
				        "skip %s: icon or artwork "
				        "changed; mak4 -t --icons 0 '%s' "
				        "first\n",
				        entry->target, entry->target);
				return (*failed)++, 0;
			}
		}
	}
	if (has) {
		if (!strcmp(theme->verb, "apply") &&
		    theme_state(theme, entry->dir) == THEME_APPLIED)
			return 0;
		entry->step = THEME_UPDATE;
	} else if (!strcmp(theme->verb, "apply")) {
		entry->step = THEME_PREPARE;
	} else {
		return 0;
	}
	entry->pid = theme_prepare(theme, entry);
	return 1;
}

static int
theme_apply(struct theme *theme)
{
	struct theme_entry *entry;
	struct vec pending = { 0 };
	size_t i, active = 0, prepared = 0, skipped = 0, cpus = cpu_workers(0);
	int failed = 0, rc;

	if (geteuid() == 0)
		die("run mak4 -t --icons as your login user; only cache "
		    "writes are elevated");
	theme_step("start");
	mkdir_p(theme->state);
	/* Every backup's state, once: resolve reuses them. */
	theme_load_backups(theme, 1);
	theme_step("states");
	for (i = 0; i < theme->nentries; i++) {
		if (active >= cpus && theme_wait_one(theme))
			active--;
		if (theme_start_entry(theme, &theme->entries[i], &skipped,
		                      &failed))
			active++;
	}
	while (active > 0 && theme_wait_one(theme))
		active--;
	for (i = 0; i < theme->nentries; i++) {
		entry = &theme->entries[i];
		if (entry->result < 0)
			continue;
		if (entry->step == THEME_UPDATE && entry->result == 3) {
			if (theme_state(theme, entry->dir) != THEME_APPLIED) {
				vpush(&pending, entry->dir);
				prepared++;
			}
			continue;
		}
		if (entry->result) {
			fprintf(stderr, "skip %s: %s failed\n", entry->target,
			        entry->step == THEME_UPDATE ? "update" :
			                                      "prepare");
			failed++;
			continue;
		}
		printf("ready %s -> %s (%zu bitmaps)\n", entry->target,
		       theme_image_label(entry->image, theme->root),
		       theme_bitmap_count(entry->dir));
		vpush(&pending, entry->dir);
		prepared++;
	}
	theme_step("prepared");
	if (pending.n)
		theme_resolve(theme, &pending);
	theme_step("resolved");
	rc = theme_write(theme, &pending);
	theme_step("written");
	printf("Themed %zu targets; %zu kept or not installed; %d failed.\n",
	       prepared, skipped, failed);
	vfree(&pending);
	return !!(rc || failed);
}

static int
theme_restore(struct theme *theme)
{
	struct vec dirs = { 0 };
	size_t i;
	int rc;

	for (i = 0; i < theme->nentries; i++)
		if (manifest_exists(theme->entries[i].dir))
			vpush(&dirs, theme->entries[i].dir);
	if (!dirs.n) {
		puts("No theme backups to restore.");
		return 0;
	}
	if (!(rc = run_core(theme->core, "restore", NULL, &dirs, elevate1)))
		printf("Restored %zu targets.\n", dirs.n);
	vfree(&dirs);
	return rc;
}

static int
theme_verify(struct theme *theme)
{
	struct theme_entry *entry;
	const char *tmp = getenv("TMPDIR");
	char dir[PATH_MAX], path[PATH_MAX], *output;
	size_t i, active = 0, good = 0, bad = 0, cpus = cpu_workers(0);
	int fd;

	theme_load_backups(theme, 0);
	snprintf(dir, sizeof(dir), "%s/mak4-verify.XXXXXX",
	         tmp && *tmp ? tmp : "/tmp");
	if (!mkdtemp(dir))
		die("mkdtemp:");
	for (i = 0; i < theme->nentries; i++) {
		entry = &theme->entries[i];
		entry->result = -1;
		if ((entry->app && !dir_exists(entry->target)) ||
		    !manifest_exists(entry->dir))
			continue;
		snprintf(path, sizeof(path), "%s/%zu", dir, i);
		if ((fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC,
		               0600)) < 0)
			die("open %s:", path);
		if (active >= cpus && theme_wait_one(theme))
			active--;
		entry->pid = spawn_exec((char *[]){ theme->core, "verify-size",
		                                    entry->dir, NULL },
		                        fd, fd);
		close(fd);
		active++;
	}
	while (active > 0 && theme_wait_one(theme))
		active--;
	for (i = 0; i < theme->nentries; i++) {
		entry = &theme->entries[i];
		if (entry->result < 0)
			continue;
		if (entry->result) {
			snprintf(path, sizeof(path), "%s/%zu", dir, i);
			output = read_text(path);
			printf("FAIL %s\n%s", entry->target,
			       output ? output : "");
			free(output);
			bad++;
		} else if (theme_state(theme, entry->dir) != THEME_APPLIED) {
			printf("FAIL %s\nUncovered live icon cache entries; "
			       "run mak4 -t --icons 1.\n",
			       entry->target);
			bad++;
		} else {
			good++;
		}
	}
	remove_tree(dir);
	printf("verify: %zu targets pass the byte-for-byte and measured-size "
	       "audit; %zu fail.\n",
	       good, bad);
	return !!bad;
}

int
theme_run(const char *root, const char *verb, int argc, char **argv)
{
	struct theme theme = { 0 };
	const char *env, *slash, *suffix;
	size_t i, len;
	int rc = 0;

	theme.root = root;
	theme.verb = verb;
	theme.table = theme_resolve_table(root);
	env = getenv("STATE");
	if (env && *env) {
		theme.state = copy_string(env);
	} else {
		char bdir[PATH_MAX], legacy[PATH_MAX];

		slash = strrchr(theme.table, '/');
		slash = slash ? slash + 1 : theme.table;
		suffix = strrchr(slash, '.');
		len = suffix && suffix != slash && !strcmp(suffix, ".tsv") ?
		              (size_t)(suffix - slash) :
		              strlen(slash);
		if (!mak4_backups_dir(root, bdir, sizeof(bdir)))
			snprintf(bdir, sizeof(bdir), "%s/backups", root);
		theme.state = pathf("%s/%.*s-theme", bdir, (int)len, slash);
		if (strcmp(verb, "apply") != 0 && !dir_exists(theme.state) &&
		    snprintf(legacy, sizeof(legacy), "%s/backups/%.*s-theme",
		             root, (int)len, slash) < (int)sizeof(legacy) &&
		    strcmp(legacy, theme.state) && dir_exists(legacy)) {
			free(theme.state);
			theme.state = copy_string(legacy);
		}
	}
	theme.core = pathf("%s/build/foldericon-core", root);
	theme.appcore = pathf("%s/build/appicon-core", root);
	theme_entries(&theme, argc, argv);
	if (!strcmp(verb, "apply") || !strcmp(verb, "update"))
		rc = theme_apply(&theme);
	else if (!strcmp(verb, "restore"))
		rc = theme_restore(&theme);
	else if (!strcmp(verb, "verify"))
		rc = theme_verify(&theme);
	else if (!strcmp(verb, "status") || !strcmp(verb, "list")) {
		int list = *verb == 'l';

		theme_load_backups(&theme, 0);
		for (i = 0; i < theme.nentries; i++) {
			struct theme_entry *e = &theme.entries[i];
			int has = manifest_exists(e->dir);
			int st = has ? theme_state(&theme, e->dir) : 0;

			if (list)
				printf("%-8s %-60s %s\n",
				       !has                ? "-" :
				       st == THEME_APPLIED ? "applied" :
				                             "backup",
				       e->target,
				       theme_image_label(e->image, root));
			else if ((!e->app || dir_exists(e->target)) && has &&
			         st != THEME_APPLIED) {
				printf("Cache mismatch: %s\n", e->target);
				rc = 1;
			}
		}
		if (!list)
			puts(rc ? "Icon cache differs from the theme." :
			          "Icon cache matches the theme.");
	} else {
		die("unknown theme command: %s", verb);
	}
	for (i = 0; i < theme.nentries; i++) {
		free(theme.entries[i].target);
		free(theme.entries[i].image);
		free(theme.entries[i].dir);
	}
	for (i = 0; i < theme.nbackups; i++) {
		free(theme.backups[i].dir);
		free(theme.backups[i].target);
	}
	free(theme.entries);
	free(theme.backups);
	free(theme.table);
	free(theme.state);
	free(theme.core);
	free(theme.appcore);
	return rc;
}
