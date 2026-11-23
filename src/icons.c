/* Single app and folder icons: argument parsing and lifecycle around the
 * native icon cores. Privileged writes go through the C root broker. */
#define _DARWIN_C_SOURCE

#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "command.h"
#include "icons.h"
#include "util.h"

#define LEN(a) (sizeof(a) / sizeof(*(a)))

static void
app_usage(void)
{
	fputs("Usage:\n"
	      "  mak4 app-icon set [--size small|large|match] APP IMAGE|DIR "
	      "[BACKUP_DIR]\n"
	      "  mak4 app-icon reset APP\n"
	      "  mak4 app-icon update BACKUP_DIR\n"
	      "  mak4 app-icon restore BACKUP_DIR\n"
	      "  mak4 app-icon verify BACKUP_DIR\n"
	      "  mak4 app-icon verify-size BACKUP_DIR\n"
	      "  mak4 app-icon inspect APP\n"
	      "  mak4 app-icon render APP OUTPUT.png\n"
	      "  mak4 app-icon refresh\n"
	      "\n"
	      "Changes rendered system-app icons in the shared IconServices "
	      "cache.\n"
	      "APP accepts a .app path or bundle ID. set/reset/restore "
	      "request administrator access.\n"
	      "reset re-renders an app's own bundle icon over the cache (the "
	      "default), so a\n"
	      "third-party app needs no stored backup to undo a theme.\n"
	      "Size: small matches measured stock Settings body bounds at "
	      "each resolution.\n"
	      "Match fits the artwork body into the body measured from each "
	      "of the app's own\n"
	      "cache bitmaps (like foldericon); IMAGE may be a directory of "
	      "sizes; update themes\n"
	      "variants rendered later. Large preserves full-canvas fitting "
	      "(default). Small excludes source padding/shadow\n"
	      "when measuring the artwork body; it is not an OS size-class "
	      "switch.\n"
	      "verify-size strictly checks a small-mode square icon against "
	      "native pixel bounds.\n"
	      "Keep the backup directory for restore. Refresh restarts your "
	      "Dock and Finder.\n"
	      "Uses private macOS APIs: tested on macOS 14.5, not a permanent "
	      "bundle edit.\n",
	      stdout);
}

static void
folder_usage(void)
{
	fputs("Usage:\n"
	      "  mak4 folder-icon set [--fit match|canvas] [--for TARGET] "
	      "[IMAGE|DIR] [BACKUP_DIR]\n"
	      "  mak4 folder-icon update BACKUP_DIR\n"
	      "  mak4 folder-icon restore BACKUP_DIR\n"
	      "  mak4 folder-icon verify BACKUP_DIR\n"
	      "  mak4 folder-icon verify-size BACKUP_DIR\n"
	      "  mak4 folder-icon inspect [TARGET]\n"
	      "  mak4 folder-icon render OUTPUT.png [SIZE [TARGET]]\n"
	      "  mak4 folder-icon refresh\n"
	      "\n"
	      "Replaces the generic macOS folder icon (every plain folder) in "
	      "the shared\n"
	      "IconServices cache. IMAGE defaults to the themed folder in "
	      "assets/icons/places/folder.\n"
	      "TARGET: folder (default, every plain folder); type:UTI for "
	      "special folders and\n"
	      "devices (type:com.apple.home-folder, "
	      "type:com.apple.trash-full, ...); or a path\n"
	      "whose own icon to change, such as / for Macintosh HD.\n"
	      "A directory is treated as several sizes of one artwork; the "
	      "smallest rendition\n"
	      "that is not upscaled is chosen for each cached bitmap.\n"
	      "Fit: match (default) fits the artwork body inside the body "
	      "measured from\n"
	      "Apple's own bitmap at each resolution; canvas fits the whole "
	      "image to the canvas.\n"
	      "update themes folder variants macOS rendered since (from its "
	      "sealed resources)\n"
	      "and adds them to the same backup. set/update/restore request "
	      "administrator\n"
	      "access. Keep the backup directory to undo.\n"
	      "Refresh restarts your Dock and Finder. Uses private macOS "
	      "APIs; tested on macOS 14.5.\n",
	      stdout);
}

static char *
default_backup(const char *root)
{
	char stamp[32];
	time_t now = time(NULL);
	struct tm tm;

	localtime_r(&now, &tm);
	strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", &tm);
	return pathf("%s/backups/%s-%d", root, stamp, (int)getpid());
}

static char *
resolve_dir(const char *path)
{
	char *resolved = realpath(path, NULL);

	if (!resolved)
		fprintf(stderr, "mak4: %s: %s\n", path, strerror(errno));
	return resolved;
}

static int
run_args(const char *core, int argc, char **argv)
{
	struct vec a = {0};
	int rc;

	vpush(&a, core);
	vpushv(&a, argc, argv);
	rc = run_inherit(vargv(&a));
	vfree(&a);
	return rc;
}

static int
elevate_backup(const char *core, const char *verb, const char *backup)
{
	return elevate_run((char *[]){(char *)core, (char *)verb,
	    (char *)backup, NULL}, 0);
}

static int
apply_verify(const char *core, const char *backup)
{
	int rc = elevate_backup(core, "apply", backup);

	return rc ? rc : run_inherit((char *[]){(char *)core, "verify",
	    (char *)backup, NULL});
}

static int
finish_apply(const char *core, const char *kind, const char *backup)
{
	char *resolved = resolve_dir(backup);
	int rc;

	if (!resolved)
		return 1;
	if (!(rc = apply_verify(core, resolved)))
		printf("Applied. Keep this backup to undo: %s\n"
		    "Run mak4 %s refresh to reload Dock and Finder icons.\n",
		    resolved, kind);
	free(resolved);
	return rc;
}

static int
require_user(const char *cmd)
{
	if (geteuid() != 0)
		return 0;
	fprintf(stderr, "Run %s as your normal login user; it elevates "
	    "only the cache write.\n", cmd);
	return 1;
}

/* Returns 1 if matched, 0 on missing value, -1 if arg does not match opt. */
static int
take_opt(int *i, int argc, char **argv, const char *opt, const char *missing,
    const char **val)
{
	size_t n = strlen(opt);

	if (!strcmp(argv[*i], opt)) {
		if (*i + 1 >= argc)
			return fprintf(stderr, "%s\n", missing), 0;
		*val = argv[++(*i)];
		return 1;
	}
	if (!strncmp(argv[*i], opt, n) && argv[*i][n] == '=') {
		*val = argv[*i] + n + 1;
		return 1;
	}
	return -1;
}

struct opt_spec { const char *flag, *missing, **dst; };

static int
parse_opts(int argc, char **argv, const struct opt_spec *opts, size_t nopts,
    struct vec *pos)
{
	int i, m;
	size_t j;

	for (i = 0; i < argc; i++) {
		for (j = 0; j < nopts; j++)
			if ((m = take_opt(&i, argc, argv, opts[j].flag,
			    opts[j].missing, opts[j].dst)) >= 0)
				break;
		if (j < nopts) {
			if (!m)
				return 2;
			continue;
		}
		if (!strcmp(argv[i], "--")) {
			vpushv(pos, argc - i - 1, argv + i + 1);
			break;
		}
		if (!strncmp(argv[i], "--", 2))
			return fprintf(stderr, "Unknown option: %s\n", argv[i]),
			    2;
		vpush(pos, argv[i]);
	}
	return 0;
}

/*
 * Dock and Finder keep icons in process; only a restart reloads the store.
 * restart_dock_finder also reapplies the Dock and Finder modules that are on,
 * which a bare killall left unloaded. MAK4_KILLALL is the fixture's seam.
 */
static void
restart_apps(int quiet_stderr)
{
	char uid[32];
	struct passwd *pw;
	const char *killall = getenv("MAK4_KILLALL");

	if (!killall || !*killall) {
		if (restart_dock_finder())
			fputs("WARNING: Dock and Finder restart or module "
			      "reload failed\n", stderr);
		return;
	}
	pw = getpwuid(getuid());
	snprintf(uid, sizeof(uid), "%d", (int)getuid());
	wait_status(spawn_exec((char *[]){(char *)killall, "-u",
	    pw ? pw->pw_name : uid, "Dock", "Finder", NULL},
	    -1, quiet_stderr ? -2 : -1));
}

static int
app_set(const char *root, const char *core, int argc, char **argv)
{
	const char *size = "large";
	const struct opt_spec opts[] = {
	    {"--size", "--size needs small or large", &size},
	};
	struct vec pos = {0}, a = {0};
	char *backup = NULL;
	int rc;

	if ((rc = parse_opts(argc, argv, opts, LEN(opts), &pos)))
		goto out;
	rc = 2;
	if (strcmp(size, "small") && strcmp(size, "large") &&
	    strcmp(size, "match")) {
		fputs("Size must be small, large, or match\n", stderr);
		goto out;
	}
	if (pos.n != 2 && pos.n != 3) {
		app_usage();
		goto out;
	}
	if (require_user("set")) {
		rc = 1;
		goto out;
	}
	backup = pos.n == 3 ? copy_string(pos.v[2]) : default_backup(root);
	vpush(&a, core);
	vpush(&a, "prepare");
	vpush(&a, pos.v[0]);
	vpush(&a, pos.v[1]);
	vpush(&a, backup);
	vpush(&a, size);
	if (!strcmp(size, "small"))
		vpushf(&a, "%s/profiles/macos14-settings.tsv", root);
	rc = run_inherit(vargv(&a));
	vfree(&a);
	if (!rc)
		rc = finish_apply(core, "app-icon", backup);
out:
	free(backup);
	vfree(&pos);
	return rc;
}

static int
app_reset(const char *core, int argc, char **argv)
{
	struct vec a = {0}, names = {0};
	char *output, *line, *save = NULL;
	int rc;

	if (argc != 2) {
		app_usage();
		return 2;
	}
	if (require_user("reset"))
		return 1;
	(void)capture3((char *[]){(char *)core, "reset-list", argv[1], NULL},
	    0, 0, &output);
	for (line = strtok_r(output, "\n", &save); line;
	     line = strtok_r(NULL, "\n", &save))
		if (*line)
			vpush(&names, line);
	free(output);
	if (!names.n) {
		fprintf(stderr,
		    "No cache entries resolved for %s; nothing to reset.\n",
		    argv[1]);
		vfree(&names);
		return 1;
	}
	vpush(&a, core);
	vpush(&a, "reset-delete");
	vpushv(&a, (int)names.n, names.v);
	rc = elevate_run(vargv(&a), 0);
	vfree(&a);
	vfree(&names);
	if (rc)
		return rc;
	restart_apps(1);
	printf("Reset %s to its bundle icon; Dock and Finder reloaded. No "
	    "backup needed.\n", argv[1]);
	return 0;
}

static int
icon_update(const char *core, const char *kind, void (*usage)(void), int argc,
    char **argv)
{
	char *backup;
	int rc;

	if (argc != 2 || geteuid() == 0)
		return usage(), 2;
	if (!(backup = resolve_dir(argv[1])))
		return 1;
	rc = run_inherit((char *[]){(char *)core, "update", backup, NULL});
	if (rc == 3)
		rc = 0;
	else if (!rc && !(rc = apply_verify(core, backup)))
		printf("Updated %s. Run mak4 %s refresh to reload Dock and "
		    "Finder icons.\n", backup, kind);
	free(backup);
	return rc;
}

static int
icon_restore(const char *core, const char *kind, void (*usage)(void), int argc,
    char **argv)
{
	char *resolved;
	int rc;

	if (argc != 2)
		return usage(), 2;
	if (!(resolved = resolve_dir(argv[1])))
		return 1;
	rc = elevate_backup(core, "restore", resolved);
	free(resolved);
	if (!rc)
		printf("Restored surviving cache entries. Run mak4 %s "
		    "refresh.\n", kind);
	return rc;
}

static int
icon_refresh(void (*usage)(void), int argc, char **argv)
{
	(void)argv;
	if (argc != 1 || geteuid() == 0)
		return usage(), 2;
	restart_apps(0);
	return 0;
}

static char *
folder_applied(const char *root, const char *core, const char *target)
{
	struct vec dirs = {0}, a = {0};
	struct dirent *entry;
	DIR *dir;
	char base[PATH_MAX], path[PATH_MAX], fit[PATH_MAX];
	char *line, *output, *save = NULL, *tab, *found = NULL;
	size_t i;

	snprintf(base, sizeof(base), "%s/backups", root);
	if (!(dir = opendir(base)))
		return NULL;
	while ((entry = readdir(dir))) {
		if (entry->d_name[0] == '.')
			continue;
		snprintf(path, sizeof(path), "%s/backups/%s", root,
		    entry->d_name);
		snprintf(fit, sizeof(fit), "%s/fit.txt", path);
		if (file_exists(fit))
			vpush(&dirs, path);
	}
	closedir(dir);
	if (!dirs.n)
		return NULL;
	qsort(dirs.v, dirs.n, sizeof(*dirs.v), mak4_name_cmp);
	vpush(&a, core);
	vpush(&a, "status");
	for (i = 0; i < dirs.n; i++) {
		snprintf(fit, sizeof(fit), "%s/fit.txt", dirs.v[i]);
		line = mak4_read_line(fit, 3);
		if (!strcmp(line && *line ? line : "folder", target))
			vpush(&a, dirs.v[i]);
		free(line);
	}
	if (a.n > 2) {
		(void)capture3(vargv(&a), 0, 0, &output);
		for (line = strtok_r(output, "\n", &save); line;
		     line = strtok_r(NULL, "\n", &save))
			if ((tab = strchr(line, '\t')) &&
			    (*tab++ = '\0', !strcmp(line, "applied"))) {
				found = copy_string(tab);
				break;
			}
		free(output);
	}
	vfree(&a);
	vfree(&dirs);
	return found;
}

static int
folder_set(const char *root, const char *core, int argc, char **argv)
{
	const char *fit = "match", *target = "folder";
	const struct opt_spec opts[] = {
	    {"--fit", "--fit needs match or canvas", &fit},
	    {"--for", "--for needs a target", &target},
	};
	struct vec pos = {0};
	char *image = NULL, *backup = NULL, *applied;
	int rc;

	if ((rc = parse_opts(argc, argv, opts, LEN(opts), &pos)))
		goto out;
	rc = 2;
	if (strcmp(fit, "match") && strcmp(fit, "canvas")) {
		fputs("Fit must be match or canvas\n", stderr);
		goto out;
	}
	if (pos.n > 2) {
		folder_usage();
		goto out;
	}
	if (!pos.n && strcmp(target, "folder")) {
		fputs("IMAGE is required for --for targets\n", stderr);
		goto out;
	}
	if (require_user("set")) {
		rc = 1;
		goto out;
	}
	if ((applied = folder_applied(root, core, target))) {
		fprintf(stderr,
		    "An icon for %s is already applied from %s.\n"
		    "Run mak4 folder-icon restore on it first, or mak4 "
		    "folder-icon update to cover new variants.\n",
		    target, applied);
		free(applied);
		rc = 1;
		goto out;
	}
	image = pos.n >= 1 ? copy_string(pos.v[0])
	                   : pathf("%s/assets/icons/places/folder", root);
	backup = pos.n == 2 ? copy_string(pos.v[1]) : default_backup(root);
	rc = run_inherit((char *[]){(char *)core, "prepare", image, backup,
	    (char *)fit, (char *)target, NULL});
	if (!rc)
		rc = finish_apply(core, "folder-icon", backup);
out:
	free(backup);
	free(image);
	vfree(&pos);
	return rc;
}

static int
icon_command(const char *root, int folder, int argc, char **argv)
{
	const char *kind = folder ? "folder-icon" : "app-icon";
	void (*usage)(void) = folder ? folder_usage : app_usage;
	char *core;
	int rc, minimum = 0, maximum = 0;

	if (!argc || !strcmp(argv[0], "-h") || !strcmp(argv[0], "--help")) {
		usage();
		return 0;
	}
	core = pathf("%s/build/%sicon-core", root, folder ? "folder" : "app");
	if (!strcmp(argv[0], "set"))
		rc = folder ? folder_set(root, core, argc - 1, argv + 1)
		            : app_set(root, core, argc - 1, argv + 1);
	else if (!folder && !strcmp(argv[0], "reset"))
		rc = app_reset(core, argc, argv);
	else if (!strcmp(argv[0], "update"))
		rc = icon_update(core, kind, usage, argc, argv);
	else if (!strcmp(argv[0], "restore"))
		rc = icon_restore(core, kind, usage, argc, argv);
	else if (!strcmp(argv[0], "refresh"))
		rc = icon_refresh(usage, argc, argv);
	else {
		if (!strcmp(argv[0], "verify") ||
		    !strcmp(argv[0], "verify-size"))
			minimum = maximum = 2;
		else if (!strcmp(argv[0], "inspect")) {
			minimum = folder ? 1 : 2;
			maximum = 2;
		} else if (!strcmp(argv[0], "render")) {
			minimum = folder ? 2 : 3;
			maximum = folder ? 4 : 3;
		}
		if (!minimum || argc < minimum || argc > maximum) {
			usage();
			rc = 2;
		} else if (folder && argc == 1) {
			rc = run_args(core, 2,
			    (char *[]){"inspect", "folder"});
		} else {
			rc = run_args(core, argc, argv);
		}
	}
	free(core);
	return rc;
}

int
app_icon(const char *root, int argc, char **argv)
{
	return icon_command(root, 0, argc, argv);
}

int
folder_icon(const char *root, int argc, char **argv)
{
	return icon_command(root, 1, argc, argv);
}
