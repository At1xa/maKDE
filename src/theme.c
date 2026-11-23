#define _DARWIN_C_SOURCE

#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "asset-path.h"
#include "util.h"
#include "command.h"
#include "theme.h"

#define LEN(a) (sizeof(a) / sizeof(*(a)))

enum { THEME_INVALID, THEME_APPLIED, THEME_PARTIAL, THEME_NONE };

enum { THEME_WRITE, THEME_PREPARE, THEME_UPDATE };

struct theme_entry {
	char *kind, *target, *image, *dir, *log;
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
	size_t nentries;
	struct theme_backup *backups;
	size_t nbackups;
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

static const char *
theme_image_label(const char *image, const char *root)
{
	const char *at = strstr(image, "/assets/icons/");

	if (at)
		return at + 14;
	if (!strncmp(image, root, strlen(root)) &&
	    image[strlen(root)] == '/')
		return image + strlen(root) + 1;
	return image;
}

static char *
theme_resolve_table(const char *root)
{
	const char *env = getenv("THEME");
	char theme_name[256], data_dir[1024], *candidate;

	if (env && *env)
		return copy_string(env);
	if (!mak4_kde_resolve_setting("MAK4_ICON_THEME", "kdeglobals][Icons",
	        "Theme", "", theme_name, sizeof(theme_name)) || !*theme_name)
		mak4_kde_resolve_setting("MAK4_THEME", "plasmarc][Theme",
		    "name", "oxygen", theme_name, sizeof(theme_name));
	if (*theme_name) {
		const char *base = strrchr(theme_name, '/');
		const char *name = (base && base[1]) ? base + 1 : theme_name;

		candidate = pathf("%s/themes/%s.tsv", root, name);
		if (file_exists(candidate))
			return candidate;
		free(candidate);
		if (mak4_kde_data_dir(data_dir, sizeof(data_dir))) {
			candidate = pathf("%s/themes/%s.tsv", data_dir, name);
			if (file_exists(candidate))
				return candidate;
			free(candidate);
		}
	}
	return pathf("%s/themes/oxygen.tsv", root);
}

static char *
theme_line(const char *path, int number)
{
	FILE *file;
	char *line = NULL;
	size_t size = 0, length;
	int i;

	if (!(file = fopen(path, "r")))
		return copy_string("");
	for (i = 0; i < number; i++)
		if (getline(&line, &size, file) < 0) {
			free(line);
			line = copy_string("");
			break;
		}
	fclose(file);
	length = strlen(line);
	if (length && line[length - 1] == '\n')
		line[length - 1] = '\0';
	return line;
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
		if (!((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z') ||
		      (*p >= '0' && *p <= '9') || *p == '.' || *p == '_' ||
		      *p == '-'))
			*p = '-';
	for (q = copy; *q == '-'; q++)
		;
	memmove(copy, q, strlen(q) + 1);
	return copy;
}

static void
theme_entries(struct theme *theme, int argc, char **argv)
{
	struct theme_entry *entry;
	FILE *file;
	char *line = NULL, *kind, *target, *image, *end, *slug;
	size_t capacity = 0;
	int i;

	if (!(file = fopen(theme->table, "r")))
		die("open %s:", theme->table);
	while (getline(&line, &capacity, file) >= 0) {
		kind = line;
		if (*kind == '#' || *kind == '\n' || !*kind)
			continue;
		if (!(target = strchr(kind, '\t')) ||
		    !(image = strchr(target + 1, '\t')))
			die("malformed theme entry in %s", theme->table);
		*target++ = '\0';
		*image++ = '\0';
		if ((end = strpbrk(image, "\t\r\n")))
			*end = '\0';
		if (strcmp(kind, "app") && strcmp(kind, "place"))
			die("unknown theme entry kind: %s", kind);
		if (!*target || !*image)
			die("empty theme target or image in %s", theme->table);
		for (i = 0; i < argc; i++)
			if (*argv[i] && strstr(target, argv[i]))
				break;
		if (argc && i == argc)
			continue;
		theme->entries = erealloc(
		    theme->entries, (theme->nentries + 1) * sizeof(*entry));
		entry = &theme->entries[theme->nentries++];
		memset(entry, 0, sizeof(*entry));
		entry->kind = copy_string(kind);
		entry->target = copy_string(target);
		{
			char data_dir[1024], *custom = NULL;

			if (mak4_kde_data_dir(data_dir, sizeof(data_dir))) {
				custom = pathf("%s/assets/icons/%s", data_dir,
				    image);
				if (!dir_exists(custom)) {
					free(custom);
					custom = NULL;
				}
			}
			entry->image = custom ? custom
			                      : pathf("%s/assets/icons/%s",
			                            theme->root, image);
		}
		slug = theme_slug(target);
		entry->dir = pathf("%s/%s", theme->state, slug);
		free(slug);
	}
	if (ferror(file))
		die("read %s:", theme->table);
	free(line);
	fclose(file);
}

static void
theme_backup_add(struct theme *theme, const char *dir)
{
	struct theme_backup *backup;
	char *path, *target;
	size_t i;

	for (i = 0; i < theme->nbackups; i++)
		if (!strcmp(theme->backups[i].dir, dir))
			return;
	path = pathf("%s/manifest.tsv", dir);
	if (!file_exists(path)) {
		free(path);
		return;
	}
	free(path);
	theme->backups =
	    erealloc(theme->backups, (theme->nbackups + 1) * sizeof(*backup));
	backup = &theme->backups[theme->nbackups++];
	memset(backup, 0, sizeof(*backup));
	backup->dir = copy_string(dir);
	path = pathf("%s/fit.txt", dir);
	if (file_exists(path)) {
		backup->target = theme_line(path, 3);
		if (!*backup->target) {
			free(backup->target);
			backup->target = copy_string("folder");
		}
	} else {
		free(path);
		path = pathf("%s/app.txt", dir);
		if (file_exists(path)) {
			target = theme_line(path, 1);
			backup->target = pathf("app:%s", target);
			free(target);
		}
	}
	free(path);
}

static int
theme_name_compare(const void *a, const void *b)
{
	return strcmp(*(char *const *)a, *(char *const *)b);
}

static void
theme_collect_backups(struct theme *theme, const char *directory)
{
	DIR *dir;
	struct dirent *entry;
	struct vec names = {0};
	char *path;
	size_t i;

	if (!(dir = opendir(directory))) {
		if (errno == ENOENT)
			return;
		die("open directory %s:", directory);
	}
	while ((entry = readdir(dir)))
		if (entry->d_name[0] != '.')
			vpush(&names, entry->d_name);
	closedir(dir);
	if (names.n)
		qsort(names.v, names.n, sizeof(*names.v), theme_name_compare);
	for (i = 0; i < names.n; i++) {
		path = pathf("%s/%s", directory, names.v[i]);
		theme_backup_add(theme, path);
		free(path);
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
	struct vec args = {0};
	char *pattern, *output, *line, *save, *tab;
	size_t i;
	int state;

	pattern = pathf("%s/backups", theme->root);
	theme_collect_backups(theme, pattern);
	free(pattern);
	if (all) {
		pattern = copy_string(theme->state);
		theme_collect_backups(theme, pattern);
		free(pattern);
	} else {
		for (i = 0; i < theme->nentries; i++)
			theme_backup_add(theme, theme->entries[i].dir);
	}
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
	save = NULL;
	for (line = strtok_r(output, "\n", &save); line;
	     line = strtok_r(NULL, "\n", &save)) {
		if (!(tab = strchr(line, '\t')))
			die("malformed theme backup status");
		*tab++ = '\0';
		state = !strcmp(line, "applied")   ? THEME_APPLIED
		        : !strcmp(line, "partial") ? THEME_PARTIAL
		        : !strcmp(line, "none")    ? THEME_NONE
		                                   : THEME_INVALID;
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
	if (getenv("MAK4_TIMING") && *getenv("MAK4_TIMING"))
		fprintf(stderr, "icon theme %6.1f ms %s\n",
		    (now.tv_sec - start.tv_sec) * 1e3 +
		    (now.tv_nsec - start.tv_nsec) / 1e6, name);
}

static int
theme_newer(const char *path, const struct timespec *time)
{
	struct stat st;
	DIR *dir;
	struct dirent *item;
	char *child;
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
		child = pathf("%s/%s", path, item->d_name);
		newer = theme_newer(child, time);
		free(child);
	}
	closedir(dir);
	return newer;
}

static size_t
theme_bitmap_count(const char *dir)
{
	FILE *file;
	char *path;
	size_t count = 0;
	int c;

	path = pathf("%s/manifest.tsv", dir);
	if (!(file = fopen(path, "r")))
		die("open %s:", path);
	free(path);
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

	if (difference)
		return difference;
	return left->order > right->order   ? 1
	       : left->order < right->order ? -1
	                                    : 0;
}

static void
theme_resolve(struct theme *theme, struct vec *pending)
{
	struct vec dirs = {0}, args = {0};
	struct theme_tile *tiles = NULL, *tile, *owner;
	struct theme_conflict *conflicts = NULL, *conflict;
	FILE *file;
	char *path, *line = NULL, *name, *before, *after;
	size_t ntiles = 0, nconflicts = 0, capacity = 0, i, j, k;

	/*
	 * States come from theme_apply's load; the store has not changed since.
	 * Backups prepared since have no state and arrive in PENDING.
	 */
	theme_collect_backups(theme, theme->state);
	for (i = 0; i < theme->nbackups; i++)
		if (theme->backups[i].state == THEME_APPLIED ||
		    theme->backups[i].state == THEME_PARTIAL) {
			for (j = 0; j < pending->n; j++)
				if (!strcmp(pending->v[j],
				            theme->backups[i].dir))
					break;
			if (j == pending->n)
				vpush(&dirs, theme->backups[i].dir);
		}
	for (i = 0; i < pending->n; i++)
		vpush(&dirs, pending->v[i]);
	for (i = 0; i < dirs.n; i++) {
		path = pathf("%s/manifest.tsv", dirs.v[i]);
		if (!(file = fopen(path, "r")))
			die("open %s:", path);
		free(path);
		while (getline(&line, &capacity, file) >= 0) {
			name = strtok(line, " \t\r\n");
			before = strtok(NULL, " \t\r\n");
			after = strtok(NULL, " \t\r\n");
			if (!name || !before || !after)
				die("malformed icon manifest in %s",
				    dirs.v[i]);
			tiles = erealloc(tiles, (ntiles + 1) * sizeof(*tile));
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
	owner = NULL;
	for (i = 0; i < ntiles; i++) {
		tile = &tiles[i];
		if (!owner || strcmp(owner->name, tile->name)) {
			owner = tile;
			continue;
		}
		if (!strcmp(owner->dir, tile->dir) ||
		    !strcmp(owner->after, tile->after))
			continue;
		for (j = 0; j < nconflicts; j++)
			if (!strcmp(conflicts[j].dir, tile->dir))
				break;
		if (j == nconflicts) {
			conflicts = erealloc(conflicts, (++nconflicts) *
			                                    sizeof(*conflict));
			memset(&conflicts[j], 0, sizeof(*conflict));
			conflicts[j].dir = tile->dir;
		}
		conflict = &conflicts[j];
		for (k = 0; k < conflict->names.n; k++)
			if (!strcmp(conflict->names.v[k], tile->name))
				break;
		if (k == conflict->names.n)
			vpush(&conflict->names, tile->name);
		vpush(&conflict->owners, strrchr(owner->dir, '/') + 1);
	}
	for (i = 0; i < nconflicts; i++) {
		conflict = &conflicts[i];
		vpush(&args, theme->core);
		vpush(&args, "forget");
		vpush(&args, conflict->dir);
		for (j = 0; j < conflict->names.n; j++)
			vpush(&args, conflict->names.v[j]);
		if (run_inherit(vargv(&args)))
			die("could not resolve shared theme bitmaps");
		vfree(&args);
		printf("shared: %s gives %zu bitmap(s) to ",
		       strrchr(conflict->dir, '/') + 1, conflict->names.n);
		qsort(conflict->owners.v, conflict->owners.n,
		      sizeof(*conflict->owners.v), theme_name_compare);
		for (j = 0; j < conflict->owners.n; j++)
			if (!j || strcmp(conflict->owners.v[j],
			                 conflict->owners.v[j - 1]))
				printf("%s ", conflict->owners.v[j]);
		putchar('\n');
		vfree(&conflict->names);
		vfree(&conflict->owners);
	}
	for (i = 0; i < ntiles; i++) {
		free(tiles[i].name);
		free(tiles[i].after);
	}
	free(tiles);
	free(conflicts);
	vfree(&dirs);
}

static pid_t
theme_prepare(struct theme *theme, struct theme_entry *entry)
{
	if (entry->step == THEME_UPDATE)
		return spawn_exec(
		    (char *[]){theme->core, "update", entry->dir, NULL}, -2,
		    -1);
	if (!strcmp(entry->kind, "app"))
		return spawn_exec((char *[]){theme->appcore, "prepare",
		                             entry->target, entry->image,
		                             entry->dir, "match", NULL},
		                  -2, -1);
	return spawn_exec((char *[]){theme->core, "prepare", entry->image,
	                             entry->dir, "match", entry->target, NULL},
	                  -2, -1);
}

static void
theme_update_cached(struct theme *theme, struct vec *dirs)
{
	struct vec args = {0};
	pid_t *children;
	long cpus = sysconf(_SC_NPROCESSORS_ONLN);
	size_t i, j, workers;
	int failed = 0;

	workers = cpus > 0 ? (size_t)cpus : 1;
	if (workers > dirs->n)
		workers = dirs->n;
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
		fd = open("/dev/null", O_WRONLY);
		if (fd < 0 || dup2(fd, STDOUT_FILENO) < 0 ||
		    dup2(fd, STDERR_FILENO) < 0)
			_exit(127);
		close(fd);
		_exit(elevate_run(argv, 1));
	}
	return wait_status(pid);
}

static int
theme_write(struct theme *theme, struct vec *dirs)
{
	struct vec args = {0};
	size_t i;
	int rc, bad = 0;

	if (!dirs->n) {
		puts("Nothing to apply.");
		return 0;
	}
	if (getenv("DRY_RUN") && *getenv("DRY_RUN")) {
		for (i = 0; i < dirs->n; i++)
			if (run_null((char *[]){theme->core, "check-size",
			                        dirs->v[i], NULL})) {
				fprintf(stderr, "FAIL size audit: %s\n",
				        dirs->v[i]);
				bad++;
			}
		printf("Dry run: %zu of %zu prepared targets pass the size "
		       "audit.\n",
		       dirs->n - bad, dirs->n);
		return bad ? 1 : 0;
	}
	if (elevate_once())
		return 1;
	/* As the user: replacements become tagged plain files apply clones. */
	vpush(&args, theme->core);
	vpush(&args, "expand");
	for (i = 0; i < dirs->n; i++)
		vpush(&args, dirs->v[i]);
	rc = run_null(vargv(&args));
	vfree(&args);
	if (rc)
		return rc;
	vpush(&args, theme->core);
	vpush(&args, "apply");
	for (i = 0; i < dirs->n; i++)
		vpush(&args, dirs->v[i]);
	rc = theme_apply_once(vargv(&args));
	if (rc) {
		theme_update_cached(theme, dirs);
		rc = elevate_run(vargv(&args), 1);
	}
	vfree(&args);
	/*
	 * No verify pass: apply checks every bitmap against the manifest and
	 * the live cache before writing it whole (iconcache.hpp change).
	 * The explicit verify command also audits rendered image sizes.
	 */
	if (!rc)
		printf("Applied %zu targets.\n", dirs->n);
	return rc;
}

static int
theme_apply(struct theme *theme)
{
	struct theme_entry *entry;
	struct vec pending = {0};
	struct stat fit;
	char *path, *stored, *resolved, *target, *real;
	const char *foreign;
	long cpus = sysconf(_SC_NPROCESSORS_ONLN);
	size_t i, j, active = 0, prepared = 0, skipped = 0;
	int failed = 0, rc;

	if (geteuid() == 0)
		die("run icon-theme as your login user; only cache writes are "
		    "elevated");
	theme_step("start");
	mkdir_p(theme->state);
	/* Every backup's state, once: resolve reuses them. */
	theme_load_backups(theme, 1);
	theme_step("states");
	if (cpus < 1)
		cpus = 1;
	for (i = 0; i < theme->nentries; i++) {
		entry = &theme->entries[i];
		entry->result = -1;
		if (!dir_exists(entry->image)) {
			fprintf(stderr,
			        "skip %s: missing %s (run "
			        "luajit src/theme-export.lua icons)\n",
			        entry->target, entry->image);
			failed++;
			continue;
		}
		if (!strcmp(entry->kind, "app") &&
		    !dir_exists(entry->target)) {
			printf("skip %s: not installed\n", entry->target);
			skipped++;
			continue;
		}
		real = !strcmp(entry->kind, "app")
		           ? realpath(entry->target, NULL)
		           : NULL;
		if (!strcmp(entry->kind, "app") && !real)
			die("resolve %s:", entry->target);
		target =
		    real ? pathf("app:%s", real) : copy_string(entry->target);
		free(real);
		foreign = theme_foreign(theme, target);
		free(target);
		if (foreign) {
			printf("keep %s: already themed by %s\n",
			       entry->target, foreign);
			skipped++;
			continue;
		}
		if (dir_exists(entry->dir)) {
			path = pathf("%s/fit.txt", entry->dir);
			stored = theme_line(path, 2);
			resolved = *stored == '/'
			               ? copy_string(stored)
			               : pathf("%s/%s", theme->root, stored);
			if (stat(path, &fit) < 0)
				memset(&fit, 0, sizeof(fit));
			free(path);
			free(stored);
			if (strcmp(resolved, entry->image) ||
			    theme_newer(entry->image, &fit.st_mtimespec)) {
				if (theme_state(theme, entry->dir) ==
				    THEME_NONE) {
					remove_tree(entry->dir);
				} else {
					fprintf(stderr,
					        "skip %s: icon or artwork "
					        "changed; mak4 icon-theme off "
					        "'%s' first\n",
					        entry->target, entry->target);
					free(resolved);
					failed++;
					continue;
				}
			}
			free(resolved);
		}
		if (dir_exists(entry->dir) && !strcmp(theme->verb, "apply")) {
			if (theme_state(theme, entry->dir) == THEME_APPLIED)
				continue;
			entry->step = THEME_UPDATE;
		} else if (dir_exists(entry->dir)) {
			entry->step = THEME_UPDATE;
		} else if (!strcmp(theme->verb, "apply")) {
			entry->step = THEME_PREPARE;
		} else {
			continue;
		}
		if (entry->step == THEME_WRITE)
			continue;
		entry->pid = theme_prepare(theme, entry);
		if (++active == (size_t)cpus) {
			for (j = 0; j <= i; j++)
				if (theme->entries[j].pid) {
					theme->entries[j].result =
					    wait_status(theme->entries[j].pid);
					theme->entries[j].pid = 0;
				}
			active = 0;
		}
	}
	for (i = 0; i < theme->nentries; i++) {
		entry = &theme->entries[i];
		if (entry->pid)
			entry->result = wait_status(entry->pid);
		if (entry->result < 0)
			continue;
		if (entry->step == THEME_UPDATE && entry->result == 3 &&
		    theme_state(theme, entry->dir) == THEME_APPLIED)
			continue;
		if (entry->result &&
		    !(entry->step == THEME_UPDATE && entry->result == 3)) {
			fprintf(stderr, "skip %s: %s failed\n", entry->target,
			        entry->step == THEME_UPDATE ? "update"
			                                    : "prepare");
			failed++;
			continue;
		}
		if (entry->step != THEME_WRITE)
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
	return rc || failed ? 1 : 0;
}

static int
theme_restore(struct theme *theme)
{
	struct vec args = {0};
	char *path;
	size_t i, count = 0;
	int rc;

	vpush(&args, theme->core);
	vpush(&args, "restore");
	for (i = 0; i < theme->nentries; i++) {
		path = pathf("%s/manifest.tsv", theme->entries[i].dir);
		if (file_exists(path)) {
			vpush(&args, theme->entries[i].dir);
			count++;
		}
		free(path);
	}
	if (!count) {
		vfree(&args);
		puts("No theme backups to restore.");
		return 0;
	}
	rc = elevate_run(vargv(&args), 1);
	vfree(&args);
	if (!rc)
		printf("Restored %zu targets.\n", count);
	return rc;
}

static int
theme_verify(struct theme *theme)
{
	struct theme_entry *entry;
	const char *tmp = getenv("TMPDIR");
	char *path, *output, *directory;
	long cpus = sysconf(_SC_NPROCESSORS_ONLN);
	size_t i, j, active = 0, good = 0, bad = 0;
	int fd;

	if (cpus < 1)
		cpus = 1;
	theme_load_backups(theme, 0);
	directory = pathf("%s/mak4-verify.XXXXXX", tmp && *tmp ? tmp : "/tmp");
	if (!mkdtemp(directory))
		die("mkdtemp:");
	for (i = 0; i < theme->nentries; i++) {
		entry = &theme->entries[i];
		if (!strcmp(entry->kind, "app") && !dir_exists(entry->target))
			continue;
		path = pathf("%s/manifest.tsv", entry->dir);
		if (!file_exists(path)) {
			free(path);
			continue;
		}
		free(path);
		entry->log = pathf("%s/%zu", directory, i);
		fd = open(entry->log, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC,
		          0600);
		if (fd < 0)
			die("open %s:", entry->log);
		entry->pid = spawn_exec(
		    (char *[]){theme->core, "verify-size", entry->dir, NULL},
		    fd, fd);
		close(fd);
		if (++active == (size_t)cpus) {
			for (j = 0; j <= i; j++)
				if (theme->entries[j].pid) {
					theme->entries[j].result =
					    wait_status(theme->entries[j].pid);
					theme->entries[j].pid = 0;
				}
			active = 0;
		}
	}
	for (i = 0; i < theme->nentries; i++) {
		entry = &theme->entries[i];
		if (!entry->log)
			continue;
		if (entry->pid)
			entry->result = wait_status(entry->pid);
		if (entry->result) {
			output = read_text(entry->log);
			printf("FAIL %s\n%s", entry->target,
			       output ? output : "");
			free(output);
			bad++;
		} else if (theme_state(theme, entry->dir) != THEME_APPLIED) {
			printf("FAIL %s\nUncovered live icon cache entries; "
			       "run mak4 icon-theme update.\n",
			       entry->target);
			bad++;
		} else {
			good++;
		}
	}
	remove_tree(directory);
	free(directory);
	printf("verify: %zu targets pass the byte-for-byte and measured-size "
	       "audit; %zu fail.\n",
	       good, bad);
	return bad ? 1 : 0;
}

int
theme_run(const char *root, const char *verb, int argc, char **argv)
{
	struct theme theme = {0};
	const char *env;
	char *name, *slash, *suffix, *path;
	size_t i;
	int rc = 0;

	theme.root = root;
	theme.verb = verb;
	theme.table = theme_resolve_table(root);
	env = getenv("STATE");
	if (env && *env) {
		theme.state = copy_string(env);
	} else {
		name = copy_string(theme.table);
		slash = strrchr(name, '/');
		slash = slash ? slash + 1 : name;
		suffix = strrchr(slash, '.');
		if (suffix && suffix != slash && !strcmp(suffix, ".tsv"))
			*suffix = '\0';
		theme.state = pathf("%s/backups/%s-theme", root, slash);
		free(name);
	}
	theme.core = pathf("%s/build/foldericon-core", root);
	theme.appcore = pathf("%s/build/appicon-core", root);
	theme_entries(&theme, argc, argv);
	if (!strcmp(verb, "apply") || !strcmp(verb, "update")) {
		rc = theme_apply(&theme);
	} else if (!strcmp(verb, "restore")) {
		rc = theme_restore(&theme);
	} else if (!strcmp(verb, "status")) {
		theme_load_backups(&theme, 0);
		for (i = 0; i < theme.nentries; i++) {
			if (!strcmp(theme.entries[i].kind, "app") &&
			    !dir_exists(theme.entries[i].target))
				continue;
			path = pathf("%s/manifest.tsv", theme.entries[i].dir);
			if (file_exists(path) &&
			    theme_state(&theme, theme.entries[i].dir) !=
			        THEME_APPLIED) {
				printf("Cache mismatch: %s\n",
				       theme.entries[i].target);
				rc = 1;
			}
			free(path);
		}
		puts(rc ? "Icon cache differs from the theme."
		        : "Icon cache matches the theme.");
	} else if (!strcmp(verb, "verify")) {
		rc = theme_verify(&theme);
	} else if (!strcmp(verb, "list")) {
		theme_load_backups(&theme, 0);
		for (i = 0; i < theme.nentries; i++) {
			path = pathf("%s/manifest.tsv", theme.entries[i].dir);
			printf("%-8s %-60s %s\n",
			       !file_exists(path) ? "-"
			       : theme_state(&theme, theme.entries[i].dir) ==
			               THEME_APPLIED
			           ? "applied"
				   : "backup",
			       theme.entries[i].target,
			       theme_image_label(theme.entries[i].image, root));
			free(path);
		}
	} else {
		die("unknown theme command: %s", verb);
	}
	for (i = 0; i < theme.nentries; i++) {
		free(theme.entries[i].kind);
		free(theme.entries[i].target);
		free(theme.entries[i].image);
		free(theme.entries[i].dir);
		free(theme.entries[i].log);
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
