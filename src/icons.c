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

#include "asset-path.h"
#include "command.h"
#include "icons.h"
#include "util.h"

#define LEN(a) (sizeof(a) / sizeof(*(a)))

static void
app_usage(FILE *out)
{
	fputs("usage: mak4 app-icon <command> [<args>]\n\n"
	      "Changes rendered application icons in the IconServices cache.\n"
	      "APP is a .app path or bundle ID; set, reset and restore elevate.\n\n"
	      "Commands:\n"
	      "   set [--size small|large|match] APP IMAGE|DIR [BACKUP_DIR]\n"
	      "                              Replace icon (default size: large)\n"
	      "   reset APP                  Reset app to its own bundle icon\n"
	      "   update BACKUP_DIR          Cover newly cached icon variants\n"
	      "   restore BACKUP_DIR         Restore icons from backup\n"
	      "   verify BACKUP_DIR          Verify cached bytes against backup\n"
	      "   verify-size BACKUP_DIR     Audit small-mode square pixel bounds\n"
	      "   inspect APP                Show cached icon entries for APP\n"
	      "   render APP OUTPUT.png      Render current IconServices icon\n"
	      "   refresh                    Restart Dock and Finder to reload\n\n"
	      "Sizes: large (full canvas), match (fit cached body), small (Settings bounds).\n",
	      out);
}

static void
folder_usage(FILE *out)
{
	fputs("usage: mak4 folder-icon <command> [<args>]\n\n"
	      "Changes folder, drive and place icons in the IconServices cache.\n"
	      "Default IMAGE is assets/icons/places/folder; set, update and restore elevate.\n\n"
	      "Commands:\n"
	      "   set [--fit match|canvas] [--for TARGET] [IMAGE|DIR] [BACKUP_DIR]\n"
	      "                              Replace icon (default fit: match)\n"
	      "   update BACKUP_DIR          Cover newly cached folder variants\n"
	      "   restore BACKUP_DIR         Restore icons from backup\n"
	      "   verify BACKUP_DIR          Verify cached bytes against backup\n"
	      "   verify-size BACKUP_DIR     Audit matched body pixel bounds\n"
	      "   inspect [TARGET]           Show cached entries (default: folder)\n"
	      "   render OUTPUT.png [SIZE [TARGET]]\n"
	      "                              Render current IconServices icon\n"
	      "   refresh                    Restart Dock and Finder to reload\n\n"
	      "Targets: folder (plain folders), type:UTI (e.g. type:com.apple.home-folder),\n"
	      "         or a directory path (e.g. /).\n",
	      out);
}

static char *
default_backup(const char *root)
{
	char base[PATH_MAX], stamp[32];
	time_t now = time(NULL);
	struct tm tm;

	localtime_r(&now, &tm);
	strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", &tm);
	if (!mak4_backups_dir(root, base, sizeof(base)))
		return pathf("%s/backups/%s-%d", root, stamp, (int)getpid());
	return pathf("%s/%s-%d", base, stamp, (int)getpid());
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
	struct vec a = { 0 };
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
	return elevate_run(
		(char *[]){ (char *)core, (char *)verb, (char *)backup, NULL },
		0);
}

static int
apply_verify(const char *core, const char *backup)
{
	int rc = elevate_backup(core, "apply", backup);

	return rc ? rc :
	            run_inherit((char *[]){ (char *)core, "verify",
	                                    (char *)backup, NULL });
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
		       "Run mak4 %s refresh to reload Dock and Finder "
		       "icons.\n",
		       resolved, kind);
	free(resolved);
	return rc;
}

static int
require_user(const char *cmd)
{
	if (geteuid() != 0)
		return 0;
	fprintf(stderr,
	        "Run %s as your normal login user; it elevates "
	        "only the cache write.\n",
	        cmd);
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

struct opt_spec {
	const char *flag, *missing, **dst;
};

static int
parse_opts(int argc, char **argv, const struct opt_spec *opts, size_t nopts,
           struct vec *pos, const char *kind)
{
	int i, m;
	size_t j;

	for (i = 0; i < argc; i++) {
		for (j = 0; j < nopts; j++)
			if ((m = take_opt(&i, argc, argv, opts[j].flag,
			                  opts[j].missing, opts[j].dst)) >= 0)
				break;
		if (j < nopts) {
			if (!m) {
				fprintf(stderr, "(see 'mak4 %s -h')\n", kind);
				return 2;
			}
			continue;
		}
		if (!strcmp(argv[i], "--")) {
			vpushv(pos, argc - i - 1, argv + i + 1);
			break;
		}
		if (!strncmp(argv[i], "--", 2))
			return fprintf(stderr,
			               "mak4: unknown option '%s' (see 'mak4 "
			               "%s -h')\n",
			               argv[i], kind),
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
			      "reload failed\n",
			      stderr);
		return;
	}
	pw = getpwuid(getuid());
	snprintf(uid, sizeof(uid), "%d", (int)getuid());
	wait_status(spawn_exec((char *[]){ (char *)killall, "-u",
	                                   pw ? pw->pw_name : uid, "Dock",
	                                   "Finder", NULL },
	                       -1, quiet_stderr ? -2 : -1));
}

static int
app_set(const char *root, const char *core, int argc, char **argv)
{
	const char *size = "large";
	const struct opt_spec opts[] = {
		{ "--size", "mak4: --size needs small, large, or match",
		  &size },
	};
	struct vec pos = { 0 }, a = { 0 };
	char *backup = NULL;
	int rc;

	if ((rc = parse_opts(argc, argv, opts, LEN(opts), &pos, "app-icon")))
		goto out;
	rc = 2;
	if (strcmp(size, "small") && strcmp(size, "large") &&
	    strcmp(size, "match")) {
		fputs("mak4: --size must be small, large, or match "
		      "(see 'mak4 app-icon -h')\n",
		      stderr);
		goto out;
	}
	if (pos.n != 2 && pos.n != 3) {
		fputs("mak4: app-icon set expects APP IMAGE|DIR [BACKUP_DIR] "
		      "(see 'mak4 app-icon -h')\n",
		      stderr);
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
	struct vec a = { 0 }, names = { 0 };
	char *output, *line, *save = NULL;
	int rc;

	if (argc != 2) {
		fputs("mak4: app-icon reset expects APP "
		      "(see 'mak4 app-icon -h')\n",
		      stderr);
		return 2;
	}
	if (require_user("reset"))
		return 1;
	(void)capture3((char *[]){ (char *)core, "reset-list", argv[1], NULL },
	               0, 0, &output);
	for (line = output ? strtok_r(output, "\n", &save) : NULL; line;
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
	vpushv(&a, (int)names.n, names.v);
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
icon_update(const char *core, const char *kind, int argc, char **argv)
{
	char *backup;
	int rc;

	if (argc != 2) {
		fprintf(stderr,
		        "mak4: %s update expects BACKUP_DIR "
		        "(see 'mak4 %s -h')\n",
		        kind, kind);
		return 2;
	}
	if (require_user("update"))
		return 1;
	if (!(backup = resolve_dir(argv[1])))
		return 1;
	rc = run_inherit((char *[]){ (char *)core, "update", backup, NULL });
	if (rc == 3)
		rc = 0;
	else if (!rc && !(rc = apply_verify(core, backup)))
		printf("Updated %s. Run mak4 %s refresh to reload Dock and "
		       "Finder icons.\n",
		       backup, kind);
	free(backup);
	return rc;
}

static int
icon_restore(const char *core, const char *kind, int argc, char **argv)
{
	char *resolved;
	int rc;

	if (argc != 2) {
		fprintf(stderr,
		        "mak4: %s restore expects BACKUP_DIR "
		        "(see 'mak4 %s -h')\n",
		        kind, kind);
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
icon_refresh(const char *kind, int argc, char **argv)
{
	(void)argv;
	if (argc != 1) {
		fprintf(stderr,
		        "mak4: %s refresh takes no arguments "
		        "(see 'mak4 %s -h')\n",
		        kind, kind);
		return 2;
	}
	if (require_user("refresh"))
		return 1;
	restart_apps(0);
	return 0;
}

static void
collect_fit_dirs(const char *base, struct vec *dirs)
{
	struct dirent *entry;
	DIR *dir;
	char path[PATH_MAX], fit[PATH_MAX];

	if (!base || !*base || !(dir = opendir(base)))
		return;
	while ((entry = readdir(dir))) {
		if (entry->d_name[0] == '.')
			continue;
		if (snprintf(path, sizeof(path), "%s/%s", base,
		             entry->d_name) >= (int)sizeof(path) ||
		    snprintf(fit, sizeof(fit), "%s/fit.txt", path) >=
		            (int)sizeof(fit))
			continue;
		if (file_exists(fit))
			vpush(dirs, path);
	}
	closedir(dir);
}

static char *
folder_applied(const char *root, const char *core, const char *target)
{
	struct vec dirs = { 0 }, a = { 0 };
	char base[PATH_MAX], legacy[PATH_MAX], fit[PATH_MAX];
	char *line, *output, *save = NULL, *tab, *found = NULL;
	size_t i;

	if (mak4_backups_dir(root, base, sizeof(base)))
		collect_fit_dirs(base, &dirs);
	else
		base[0] = '\0';
	if (snprintf(legacy, sizeof(legacy), "%s/backups", root) <
	            (int)sizeof(legacy) &&
	    strcmp(legacy, base))
		collect_fit_dirs(legacy, &dirs);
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
		for (line = output ? strtok_r(output, "\n", &save) : NULL; line;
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
		{ "--fit", "mak4: --fit needs match or canvas", &fit },
		{ "--for", "mak4: --for needs a target", &target },
	};
	struct vec pos = { 0 };
	char icons_dir[PATH_MAX];
	char *image = NULL, *backup = NULL, *applied;
	int rc;

	if ((rc = parse_opts(argc, argv, opts, LEN(opts), &pos,
	                     "folder-icon")))
		goto out;
	rc = 2;
	if (strcmp(fit, "match") && strcmp(fit, "canvas")) {
		fputs("mak4: --fit must be match or canvas "
		      "(see 'mak4 folder-icon -h')\n",
		      stderr);
		goto out;
	}
	if (pos.n > 2) {
		fputs("mak4: folder-icon set takes at most IMAGE|DIR and "
		      "BACKUP_DIR (see 'mak4 folder-icon -h')\n",
		      stderr);
		goto out;
	}
	if (!pos.n && strcmp(target, "folder")) {
		fputs("mak4: IMAGE|DIR is required for --for targets "
		      "(see 'mak4 folder-icon -h')\n",
		      stderr);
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
	image = pos.n >= 1 ? copy_string(pos.v[0]) :
	        mak4_asset_dir(root, "icons", icons_dir, sizeof(icons_dir)) ?
	                     pathf("%s/places/folder", icons_dir) :
	                     pathf("%s/assets/icons/places/folder", root);
	backup = pos.n == 2 ? copy_string(pos.v[1]) : default_backup(root);
	rc = run_inherit((char *[]){ (char *)core, "prepare", image, backup,
	                             (char *)fit, (char *)target, NULL });
	if (!rc)
		rc = finish_apply(core, "folder-icon", backup);
out:
	free(backup);
	free(image);
	vfree(&pos);
	return rc;
}

static int
is_icon_subcmd(int folder, const char *s)
{
	return !strcmp(s, "set") || (!folder && !strcmp(s, "reset")) ||
	       !strcmp(s, "update") || !strcmp(s, "restore") ||
	       !strcmp(s, "refresh") || !strcmp(s, "verify") ||
	       !strcmp(s, "verify-size") || !strcmp(s, "inspect") ||
	       !strcmp(s, "render");
}

static int
has_icon_help(int argc, char **argv)
{
	int i;

	for (i = 0; i < argc && strcmp(argv[i], "--"); i++)
		if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help"))
			return 1;
	return 0;
}

static int
icon_command(const char *root, int folder, int argc, char **argv)
{
	const char *kind = folder ? "folder-icon" : "app-icon";
	void (*usage)(FILE *) = folder ? folder_usage : app_usage;
	char *core;
	int rc, minimum = 0, maximum = 0;

	if (!argc) {
		usage(stderr);
		return 1;
	}
	if (!strcmp(argv[0], "-h") || !strcmp(argv[0], "--help") ||
	    (is_icon_subcmd(folder, argv[0]) &&
	     has_icon_help(argc - 1, argv + 1))) {
		usage(stdout);
		return 0;
	}
	core = pathf("%s/build/%sicon-core", root, folder ? "folder" : "app");
	if (!strcmp(argv[0], "set"))
		rc = folder ? folder_set(root, core, argc - 1, argv + 1) :
		              app_set(root, core, argc - 1, argv + 1);
	else if (!folder && !strcmp(argv[0], "reset"))
		rc = app_reset(core, argc, argv);
	else if (!strcmp(argv[0], "update"))
		rc = icon_update(core, kind, argc, argv);
	else if (!strcmp(argv[0], "restore"))
		rc = icon_restore(core, kind, argc, argv);
	else if (!strcmp(argv[0], "refresh"))
		rc = icon_refresh(kind, argc, argv);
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
		if (!minimum) {
			fprintf(stderr,
			        "mak4: unknown %s command '%s' "
			        "(see 'mak4 %s -h')\n",
			        kind, argv[0], kind);
			rc = 2;
		} else if (argc < minimum || argc > maximum) {
			fprintf(stderr,
			        "mak4: invalid arguments for %s %s "
			        "(see 'mak4 %s -h')\n",
			        kind, argv[0], kind);
			rc = 2;
		} else if (folder && argc == 1) {
			rc = run_args(core, 2,
			              (char *[]){ "inspect", "folder" });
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
