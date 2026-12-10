/* Single folder icons: argument parsing and lifecycle around the
 * native icon core. Privileged writes go through the C root broker. */
#define _DARWIN_C_SOURCE

#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <pwd.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#include "asset-path.h"
#include "command.h"
#include "icons.h"
#include "util.h"

static void
folder_usage(FILE *out)
{
	fputs("usage: mak4 -t --folder [set | restore | -s] [<args>]\n\n"
	      "Changes folder, drive and place icons in the IconServices "
	      "cache (default: -s).\n"
	      "Default IMAGE is assets/icons/places/folder; set and restore "
	      "elevate.\n\n"
	      "Commands:\n"
	      "   set [--fit match|canvas] [--for TARGET] [IMAGE|DIR] "
	      "[BACKUP_DIR]\n"
	      "                              Replace icon (default fit: "
	      "match), restart\n"
	      "                              Dock and Finder\n"
	      "   restore BACKUP_DIR         Restore icons, restart Dock and "
	      "Finder\n"
	      "   -s [BACKUP_DIR | TARGET]   Verify backup or inspect target "
	      "(default: folder)\n\n"
	      "Targets: folder (plain folders), type:UTI (e.g. "
	      "type:com.apple.home-folder),\n"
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
finish_apply(const char *core, const char *backup)
{
	char *resolved = resolve_dir(backup);
	int rc;

	if (!resolved)
		return 1;
	if (!(rc = apply_verify(core, resolved))) {
		printf("Applied. Keep this backup to undo: %s\n", resolved);
		restart_apps(1);
	}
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
	if (!rc) {
		puts("Restored surviving cache entries.");
		restart_apps(1);
	}
	return rc;
}

static int
icon_status(const char *core, const char *kind, int argc, char **argv)
{
	char manifest[PATH_MAX];
	char *resolved;
	const char *arg;
	int rc;

	if (argc > 2) {
		fprintf(stderr,
		        "mak4: %s -s takes at most BACKUP_DIR or TARGET "
		        "(see 'mak4 %s -h')\n",
		        kind, kind);
		return 2;
	}
	if (argc < 2)
		return run_inherit(
			(char *[]){ (char *)core, "inspect", "folder", NULL });
	arg = argv[1];
	if (dir_exists(arg) &&
	    snprintf(manifest, sizeof(manifest), "%s/manifest.tsv", arg) <
	            (int)sizeof(manifest) &&
	    file_exists(manifest)) {
		if (!(resolved = resolve_dir(arg)))
			return 1;
		rc = run_inherit(
			(char *[]){ (char *)core, "verify", resolved, NULL });
		free(resolved);
		return rc;
	}
	return run_inherit(
		(char *[]){ (char *)core, "inspect", (char *)arg, NULL });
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
		for (line = output ? strtok_r(output, "\n", &save) : NULL;
		     line; line = strtok_r(NULL, "\n", &save))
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
	const char *fit = "match", *target = "folder", *pos[2] = { 0 };
	char icons_dir[PATH_MAX];
	char *image, *backup, *applied;
	int i, npos = 0, rc;

	for (i = 0; i < argc; i++) {
		const char *a = argv[i], **dst, *miss;

		if (!strcmp(a, "--")) {
			while (++i < argc) {
				if (npos < 2)
					pos[npos] = argv[i];
				npos++;
			}
			break;
		}
		if (!strcmp(a, "--fit") || !strncmp(a, "--fit=", 6)) {
			dst = &fit;
			miss = "match or canvas";
		} else if (!strcmp(a, "--for") || !strncmp(a, "--for=", 6)) {
			dst = &target;
			miss = "a target";
		} else if (!strncmp(a, "--", 2)) {
			fprintf(stderr,
			        "mak4: unknown option '%s' "
			        "(see 'mak4 -t --folder -h')\n",
			        a);
			return 2;
		} else {
			if (npos < 2)
				pos[npos] = a;
			npos++;
			continue;
		}
		if (a[5] == '=') {
			*dst = a + 6;
		} else if (i + 1 < argc) {
			*dst = argv[++i];
		} else {
			fprintf(stderr,
			        "mak4: %s needs %s\n"
			        "(see 'mak4 -t --folder -h')\n",
			        a, miss);
			return 2;
		}
	}
	if (strcmp(fit, "match") && strcmp(fit, "canvas")) {
		fputs("mak4: --fit must be match or canvas "
		      "(see 'mak4 -t --folder -h')\n",
		      stderr);
		return 2;
	}
	if (npos > 2) {
		fputs("mak4: -t --folder set takes at most IMAGE|DIR and "
		      "BACKUP_DIR (see 'mak4 -t --folder -h')\n",
		      stderr);
		return 2;
	}
	if (!npos && strcmp(target, "folder")) {
		fputs("mak4: IMAGE|DIR is required for --for targets "
		      "(see 'mak4 -t --folder -h')\n",
		      stderr);
		return 2;
	}
	if (require_user("set"))
		return 1;
	if ((applied = folder_applied(root, core, target))) {
		fprintf(stderr,
		        "An icon for %s is already applied from %s.\n"
		        "Run mak4 -t --folder restore on it first.\n",
		        target, applied);
		free(applied);
		return 1;
	}
	image = npos >= 1 ? copy_string(pos[0]) :
	        mak4_asset_dir(root, "icons", icons_dir, sizeof(icons_dir)) ?
	                    pathf("%s/places/folder", icons_dir) :
	                    pathf("%s/assets/icons/places/folder", root);
	backup = npos == 2 ? copy_string(pos[1]) : default_backup(root);
	rc = run_inherit((char *[]){ (char *)core, "prepare", image, backup,
	                             (char *)fit, (char *)target, NULL });
	if (!rc)
		rc = finish_apply(core, backup);
	free(backup);
	free(image);
	return rc;
}

static int
is_icon_subcmd(const char *s)
{
	return !strcmp(s, "set") || !strcmp(s, "restore") || !strcmp(s, "-s");
}

static int
has_icon_help(int argc, char **argv)
{
	int i;

	for (i = 0; i < argc && strcmp(argv[i], "--"); i++)
		if (!strcmp(argv[i], "-h"))
			return 1;
	return 0;
}

int
folder_icon(const char *root, int argc, char **argv)
{
	const char *kind = "-t --folder";
	char *core;
	int rc;

	if (argc &&
	    (!strcmp(argv[0], "-h") ||
	     (is_icon_subcmd(argv[0]) && has_icon_help(argc - 1, argv + 1)))) {
		folder_usage(stdout);
		return 0;
	}
	core = pathf("%s/build/foldericon-core", root);
	if (!argc || !strcmp(argv[0], "-s")) {
		rc = icon_status(core, kind, argc, argv);
	} else if (!strcmp(argv[0], "set")) {
		rc = folder_set(root, core, argc - 1, argv + 1);
	} else if (!strcmp(argv[0], "restore")) {
		rc = icon_restore(core, kind, argc, argv);
	} else {
		fprintf(stderr,
		        "mak4: unknown %s command '%s' "
		        "(see 'mak4 %s -h')\n",
		        kind, argv[0], kind);
		rc = 2;
	}
	free(core);
	return rc;
}
