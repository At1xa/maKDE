/* Single app and folder icons: argument parsing and lifecycle around the
 * native icon cores. Privileged writes go through the C root broker. */
#define _DARWIN_C_SOURCE

#include <dirent.h>
#include <errno.h>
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

static void app_usage(void);
static void folder_usage(void);
static int app_set(const char *root, const char *core, int argc,
                   char **argv);
static int app_reset(const char *core, int argc, char **argv);
static int icon_update(const char *core, const char *kind,
                       void (*usage)(void), int argc, char **argv);
static int icon_restore(const char *core, const char *kind,
                        void (*usage)(void), int argc, char **argv);
static int icon_refresh(void (*usage)(void), int argc, char **argv);
static int folder_set(const char *root, const char *core, int argc,
                      char **argv);
static char *folder_applied(const char *root, const char *core,
                            const char *target);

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
	      "IconServices cache. IMAGE defaults to the Oxygen folder in "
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
	time_t now;
	struct tm tm;

	now = time(NULL);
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
	int i, rc;

	vpush(&a, core);
	for (i = 0; i < argc; i++)
		vpush(&a, argv[i]);
	rc = run_inherit(vargv(&a));
	vfree(&a);
	return rc;
}

static int
elevate_backup(const char *core, const char *verb, const char *backup)
{
	struct vec a = {0};
	int rc;

	vpush(&a, core);
	vpush(&a, verb);
	vpush(&a, backup);
	rc = elevate_run(vargv(&a), 0);
	vfree(&a);
	return rc;
}

static int
verify_backup(const char *core, const char *backup)
{
	char *argv[] = {(char *)core, "verify", (char *)backup, NULL};

	return run_inherit(argv);
}

/*
 * Dock and Finder keep icons in process; only a restart reloads the store.
 * restart_dock_finder also reapplies the Dock and Finder modules that are on,
 * which a bare killall left unloaded. MAK4_KILLALL is the fixture's seam.
 */
static void
restart_apps(int quiet_stderr)
{
	char uid[32], *argv[6];
	struct passwd *pw;
	const char *killall = getenv("MAK4_KILLALL");

	if (!killall || !*killall) {
		if (restart_dock_finder())
			fputs("WARNING: Dock and Finder restart or module "
			      "reload failed\n", stderr);
		return;
	}
	pw = getpwuid(getuid());
	if (pw) {
		argv[2] = pw->pw_name;
	} else {
		snprintf(uid, sizeof(uid), "%d", (int)getuid());
		argv[2] = uid;
	}
	argv[0] = (char *)killall;
	argv[1] = "-u";
	argv[3] = "Dock";
	argv[4] = "Finder";
	argv[5] = NULL;
	wait_status(spawn_exec(argv, -1, quiet_stderr ? -2 : -1));
}

static int
app_set(const char *root, const char *core, int argc, char **argv)
{
	const char *size = "large";
	struct vec pos = {0}, a = {0};
	char *backup = NULL, *resolved = NULL;
	int i, rc;

	for (i = 0; i < argc; i++) {
		if (!strcmp(argv[i], "--size")) {
			if (i + 1 >= argc) {
				fputs("--size needs small or large\n", stderr);
				rc = 2;
				goto out;
			}
			size = argv[++i];
		} else if (!strncmp(argv[i], "--size=", 7)) {
			size = argv[i] + 7;
		} else if (!strcmp(argv[i], "--")) {
			while (++i < argc)
				vpush(&pos, argv[i]);
			break;
		} else if (!strncmp(argv[i], "--", 2)) {
			fprintf(stderr, "Unknown option: %s\n", argv[i]);
			rc = 2;
			goto out;
		} else {
			vpush(&pos, argv[i]);
		}
	}
	if (strcmp(size, "small") && strcmp(size, "large") &&
	    strcmp(size, "match")) {
		fputs("Size must be small, large, or match\n", stderr);
		rc = 2;
		goto out;
	}
	if (pos.n != 2 && pos.n != 3) {
		app_usage();
		rc = 2;
		goto out;
	}
	if (geteuid() == 0) {
		fputs("Run set as your normal login user; it elevates "
		      "only the cache write.\n",
		      stderr);
		rc = 1;
		goto out;
	}
	backup = pos.n == 3 ? copy_string(pos.v[2]) : default_backup(root);
	vpush(&a, core);
	vpush(&a, "prepare");
	vpush(&a, pos.v[0]);
	vpush(&a, pos.v[1]);
	vpush(&a, backup);
	if (!strcmp(size, "match")) {
		vpush(&a, "match");
	} else {
		vpush(&a, size);
		if (!strcmp(size, "small"))
			vpush_owned(&a,
			            pathf("%s/profiles/macos14-settings.tsv",
			                  root));
	}
	rc = run_inherit(vargv(&a));
	vfree(&a);
	if (rc)
		goto out;
	if (!(resolved = resolve_dir(backup))) {
		rc = 1;
		goto out;
	}
	if (!(rc = elevate_backup(core, "apply", resolved)) &&
	    !(rc = verify_backup(core, resolved)))
		printf("Applied. Keep this backup to undo: %s\n"
		       "Run mak4 app-icon refresh to reload Dock and Finder "
		       "icons.\n",
		       resolved);
out:
	free(resolved);
	free(backup);
	vfree(&pos);
	return rc;
}

static int
app_reset(const char *core, int argc, char **argv)
{
	struct vec a = {0}, names = {0};
	char *output, *line, *save = NULL;
	size_t i;
	int rc;

	if (argc != 2) {
		app_usage();
		return 2;
	}
	if (geteuid() == 0) {
		fputs("Run reset as your normal login user; it elevates "
		      "only the cache write.\n",
		      stderr);
		return 1;
	}
	vpush(&a, core);
	vpush(&a, "reset-list");
	vpush(&a, argv[1]);
	(void)capture3(vargv(&a), 0, 0, &output);
	vfree(&a);
	for (line = strtok_r(output, "\n", &save); line;
	     line = strtok_r(NULL, "\n", &save))
		if (*line)
			vpush(&names, line);
	free(output);
	if (!names.n) {
		fprintf(stderr,
		        "No cache entries resolved for %s; nothing to "
		        "reset.\n",
		        argv[1]);
		vfree(&names);
		return 1;
	}
	vpush(&a, core);
	vpush(&a, "reset-delete");
	for (i = 0; i < names.n; i++)
		vpush(&a, names.v[i]);
	rc = elevate_run(vargv(&a), 0);
	vfree(&a);
	vfree(&names);
	if (rc)
		return rc;
	restart_apps(1);
	printf("Reset %s to its bundle icon; Dock and Finder reloaded. No "
	       "backup needed.\n",
	       argv[1]);
	return 0;
}

static int
icon_update(const char *core, const char *kind, void (*usage)(void), int argc,
            char **argv)
{
	struct vec a = {0};
	char *backup, *resolved;
	int rc;

	if (argc != 2 || geteuid() == 0) {
		usage();
		return 2;
	}
	if (!(resolved = resolve_dir(argv[1])))
		return 1;
	backup = copy_string(resolved);
	free(resolved);
	vpush(&a, core);
	vpush(&a, "update");
	vpush(&a, backup);
	rc = run_inherit(vargv(&a));
	vfree(&a);
	if (rc == 3) {
		free(backup);
		return 0;
	}
	if (!rc)
		rc = elevate_backup(core, "apply", backup);
	if (!rc)
		rc = verify_backup(core, backup);
	if (!rc)
		printf("Updated %s. Run mak4 %s refresh to reload Dock and "
		       "Finder icons.\n",
		       backup, kind);
	free(backup);
	return rc;
}

static int
icon_restore(const char *core, const char *kind, void (*usage)(void), int argc,
             char **argv)
{
	char *resolved;
	int rc;

	if (argc != 2) {
		usage();
		return 2;
	}
	if (!(resolved = resolve_dir(argv[1])))
		return 1;
	rc = elevate_backup(core, "restore", resolved);
	free(resolved);
	if (!rc)
		printf("Restored surviving cache entries. Run mak4 %s "
		       "refresh.\n",
		       kind);
	return rc;
}

static int
icon_refresh(void (*usage)(void), int argc, char **argv)
{
	(void)argv;
	if (argc != 1 || geteuid() == 0) {
		usage();
		return 2;
	}
	restart_apps(0);
	return 0;
}

static char *
read_line(const char *path, int number)
{
	FILE *file;
	char *line = NULL;
	size_t capacity = 0, length;
	int i;

	if (!(file = fopen(path, "r")))
		return NULL;
	for (i = 0; i < number; i++) {
		if (getline(&line, &capacity, file) < 0) {
			free(line);
			line = NULL;
			break;
		}
	}
	fclose(file);
	if (line) {
		length = strlen(line);
		if (length && line[length - 1] == '\n')
			line[length - 1] = '\0';
	}
	return line;
}

static int
name_compare(const void *a, const void *b)
{
	return strcmp(*(char *const *)a, *(char *const *)b);
}

static char *
folder_applied(const char *root, const char *core, const char *target)
{
	struct vec dirs = {0}, a = {0};
	struct dirent *entry;
	DIR *dir;
	char *base, *path, *fit, *line, *output, *save = NULL, *tab;
	char *found = NULL;
	size_t i;

	base = pathf("%s/backups", root);
	if (!(dir = opendir(base))) {
		free(base);
		return NULL;
	}
	free(base);
	while ((entry = readdir(dir))) {
		if (entry->d_name[0] == '.')
			continue;
		path = pathf("%s/backups/%s", root, entry->d_name);
		fit = pathf("%s/fit.txt", path);
		if (file_exists(fit))
			vpush(&dirs, path);
		free(fit);
		free(path);
	}
	closedir(dir);
	if (!dirs.n)
		return NULL;
	qsort(dirs.v, dirs.n, sizeof(*dirs.v), name_compare);
	vpush(&a, core);
	vpush(&a, "status");
	for (i = 0; i < dirs.n; i++) {
		fit = pathf("%s/fit.txt", dirs.v[i]);
		line = read_line(fit, 3);
		free(fit);
		if (!line || !*line) {
			free(line);
			line = copy_string("folder");
		}
		if (!strcmp(line, target)) {
			vpush(&a, dirs.v[i]);
		}
		free(line);
	}
	if (a.n == 2) {
		vfree(&a);
		vfree(&dirs);
		return NULL;
	}
	(void)capture3(vargv(&a), 0, 0, &output);
	vfree(&a);
	for (line = strtok_r(output, "\n", &save); line;
	     line = strtok_r(NULL, "\n", &save)) {
		if (!(tab = strchr(line, '\t')))
			continue;
		*tab++ = '\0';
		if (!strcmp(line, "applied")) {
			found = copy_string(tab);
			break;
		}
	}
	free(output);
	vfree(&dirs);
	return found;
}

static int
folder_set(const char *root, const char *core, int argc, char **argv)
{
	const char *fit = "match", *target = "folder";
	struct vec pos = {0}, a = {0};
	char *image = NULL, *backup = NULL, *resolved = NULL, *applied;
	int i, rc;

	for (i = 0; i < argc; i++) {
		if (!strcmp(argv[i], "--fit")) {
			if (i + 1 >= argc) {
				fputs("--fit needs match or canvas\n", stderr);
				rc = 2;
				goto out;
			}
			fit = argv[++i];
		} else if (!strncmp(argv[i], "--fit=", 6)) {
			fit = argv[i] + 6;
		} else if (!strcmp(argv[i], "--for")) {
			if (i + 1 >= argc) {
				fputs("--for needs a target\n", stderr);
				rc = 2;
				goto out;
			}
			target = argv[++i];
		} else if (!strncmp(argv[i], "--for=", 6)) {
			target = argv[i] + 6;
		} else if (!strcmp(argv[i], "--")) {
			while (++i < argc)
				vpush(&pos, argv[i]);
			break;
		} else if (!strncmp(argv[i], "--", 2)) {
			fprintf(stderr, "Unknown option: %s\n", argv[i]);
			rc = 2;
			goto out;
		} else {
			vpush(&pos, argv[i]);
		}
	}
	if (strcmp(fit, "match") && strcmp(fit, "canvas")) {
		fputs("Fit must be match or canvas\n", stderr);
		rc = 2;
		goto out;
	}
	if (pos.n > 2) {
		folder_usage();
		rc = 2;
		goto out;
	}
	if (!pos.n && strcmp(target, "folder")) {
		fputs("IMAGE is required for --for targets\n", stderr);
		rc = 2;
		goto out;
	}
	if (geteuid() == 0) {
		fputs("Run set as your normal login user; it elevates "
		      "only the cache write.\n",
		      stderr);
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
	vpush(&a, core);
	vpush(&a, "prepare");
	vpush(&a, image);
	vpush(&a, backup);
	vpush(&a, fit);
	vpush(&a, target);
	rc = run_inherit(vargv(&a));
	vfree(&a);
	if (rc)
		goto out;
	if (!(resolved = resolve_dir(backup))) {
		rc = 1;
		goto out;
	}
	if (!(rc = elevate_backup(core, "apply", resolved)) &&
	    !(rc = verify_backup(core, resolved)))
		printf("Applied. Keep this backup to undo: %s\n"
		       "Run mak4 folder-icon refresh to reload Dock and "
		       "Finder icons.\n",
		       resolved);
out:
	free(resolved);
	free(backup);
	free(image);
	vfree(&pos);
	return rc;
}

int
app_icon(const char *root, int argc, char **argv)
{
	const char *core;
	int rc;

	core = pathf("%s/build/appicon-core", root);
	if (!argc) {
		app_usage();
		rc = 0;
	} else if (!strcmp(argv[0], "set")) {
		rc = app_set(root, core, argc - 1, argv + 1);
	} else if (!strcmp(argv[0], "reset")) {
		rc = app_reset(core, argc, argv);
	} else if (!strcmp(argv[0], "update")) {
		rc = icon_update(core, "app-icon", app_usage, argc, argv);
	} else if (!strcmp(argv[0], "restore")) {
		rc = icon_restore(core, "app-icon", app_usage, argc, argv);
	} else if (!strcmp(argv[0], "verify") ||
	           !strcmp(argv[0], "verify-size") ||
	           !strcmp(argv[0], "inspect")) {
		if (argc != 2) {
			app_usage();
			rc = 2;
		} else {
			rc = run_args(core, argc, argv);
		}
	} else if (!strcmp(argv[0], "render")) {
		if (argc != 3) {
			app_usage();
			rc = 2;
		} else {
			rc = run_args(core, argc, argv);
		}
	} else if (!strcmp(argv[0], "refresh")) {
		rc = icon_refresh(app_usage, argc, argv);
	} else if (!strcmp(argv[0], "-h") || !strcmp(argv[0], "--help")) {
		app_usage();
		rc = 0;
	} else {
		app_usage();
		rc = 2;
	}
	free((char *)core);
	return rc;
}

int
folder_icon(const char *root, int argc, char **argv)
{
	const char *core;
	int rc;

	core = pathf("%s/build/foldericon-core", root);
	if (!argc) {
		folder_usage();
		rc = 0;
	} else if (!strcmp(argv[0], "set")) {
		rc = folder_set(root, core, argc - 1, argv + 1);
	} else if (!strcmp(argv[0], "update")) {
		rc = icon_update(core, "folder-icon", folder_usage, argc,
		                 argv);
	} else if (!strcmp(argv[0], "restore")) {
		rc = icon_restore(core, "folder-icon", folder_usage, argc,
		                  argv);
	} else if (!strcmp(argv[0], "verify") ||
	           !strcmp(argv[0], "verify-size")) {
		if (argc != 2) {
			folder_usage();
			rc = 2;
		} else {
			rc = run_args(core, argc, argv);
		}
	} else if (!strcmp(argv[0], "inspect")) {
		char *args[] = {"inspect", argc == 2 ? argv[1] : "folder"};

		if (argc > 2) {
			folder_usage();
			rc = 2;
		} else {
			rc = run_args(core, LEN(args), args);
		}
	} else if (!strcmp(argv[0], "render")) {
		if (argc < 2 || argc > 4) {
			folder_usage();
			rc = 2;
		} else {
			rc = run_args(core, argc, argv);
		}
	} else if (!strcmp(argv[0], "refresh")) {
		rc = icon_refresh(folder_usage, argc, argv);
	} else if (!strcmp(argv[0], "-h") || !strcmp(argv[0], "--help")) {
		folder_usage();
		rc = 0;
	} else {
		folder_usage();
		rc = 2;
	}
	free((char *)core);
	return rc;
}
