#define _DARWIN_C_SOURCE

#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <errno.h>
#include <limits.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>

#include "icon-bitmap.h"
#include "util.h"
#include "icon-cache.h"
#include "icon-fit.h"
#include "objc.h"

char *argv0 = "foldericon-core";

struct digest_entry {
	char *target;
	char digest[256];
};

struct status_ctx {
	char **argv;
	struct vec *live;
	const char **states;
};

static int
status_step(int i, void *raw, char *err, size_t errcap)
{
	struct status_ctx *s = raw;

	(void)err;
	(void)errcap;
	s->states[i] = mak4_icon_apply_state(s->argv[i + 2], &s->live[i]);
	return 0;
}

static void
run_status(int argc, char **argv)
{
	struct mak4_icon_cache_index index;
	struct vec *live;
	const char **states;
	struct digest_entry *digests = NULL;
	size_t ndigests = 0, dcap = 0, i;
	int n = argc - 2, j;
	struct status_ctx sctx;

	mak4_icon_cache_index_read(&index);
	live = ecalloc((size_t)n, sizeof(*live));
	states = ecalloc((size_t)n, sizeof(*states));
	for (j = 2; j < argc; j++) {
		char fit_path[PATH_MAX], app_path[PATH_MAX];
		char target[PATH_MAX] = "";
		struct mak4_icon_fit_info info;

		mak4_icon_join(fit_path, sizeof(fit_path), argv[j], "fit.txt");
		mak4_icon_join(app_path, sizeof(app_path), argv[j], "app.txt");
		if (mak4_icon_exists(fit_path)) {
			if (mak4_icon_read_fit(argv[j], &info, 0) == 0)
				snprintf(target, sizeof(target), "%s",
				         info.target);
		} else if (mak4_icon_exists(app_path)) {
			char *line = mak4_read_line(app_path, 1);

			if (line && *line)
				snprintf(target, sizeof(target), "app:%s",
				         line);
			free(line);
		}
		if (target[0]) {
			const char *dig = NULL;
			const struct vec *hit;

			for (i = 0; i < ndigests; i++) {
				if (!strcmp(digests[i].target, target)) {
					dig = digests[i].digest;
					break;
				}
			}
			if (!dig) {
				if (ndigests == dcap)
					digests = erealloc(
						digests,
						(dcap = dcap ? dcap * 2 : 16) *
							sizeof(*digests));
				digests[ndigests].target = copy_string(target);
				mak4_icon_target_digest(
					target, digests[ndigests].digest,
					sizeof(digests[ndigests].digest));
				dig = digests[ndigests++].digest;
			}
			if (dig[0] &&
			    (hit = mak4_icon_cache_index_find(&index, dig)))
				for (i = 0; i < hit->n; i++)
					mak4_icon_set_add(&live[j - 2],
					                  hit->v[i]);
		}
	}
	sctx.argv = argv;
	sctx.live = live;
	sctx.states = states;
	mak4_icon_each_parallel(n, status_step, &sctx);
	for (j = 2; j < argc; j++)
		printf("%s\t%s\n", states[j - 2], argv[j]);
	for (i = 0; i < ndigests; i++)
		free(digests[i].target);
	free(digests);
	for (j = 0; j < n; j++)
		vfree(&live[j]);
	free(live);
	free(states);
	mak4_icon_cache_index_free(&index);
}

static int
parse_size_arg(const char *s)
{
	char *end = NULL;
	long val;

	errno = 0;
	val = strtol(s, &end, 10);
	if (!s[0] || !end || *end || errno == ERANGE || val <= 0 ||
	    val > INT_MAX)
		die("Invalid size: %s", s);
	return (int)val;
}

int
main(int argc, char **argv)
{
	void *pool = mak4_icon_init();
	const char *cmd = argc > 1 ? argv[1] : "";
	int status = 0;

	if (!strcmp(cmd, "prepare") && argc >= 4 && argc <= 6) {
		struct mak4_icon_fit_info info;
		char out[PATH_MAX];

		snprintf(info.fit, sizeof(info.fit), "%s",
		         argc >= 5 ? argv[4] : "match");
		mak4_icon_normalize_path(argv[2], info.image,
		                         sizeof(info.image));
		mak4_icon_normalize_path(argv[3], out, sizeof(out));
		snprintf(info.target, sizeof(info.target), "%s",
		         argc == 6 ? argv[5] : "folder");
		mak4_icon_prepare_fit(&info, out);
	} else if (!strcmp(cmd, "forget") && argc >= 4) {
		char dir[PATH_MAX];
		struct vec names = { 0 };
		int i;

		mak4_icon_normalize_path(argv[2], dir, sizeof(dir));
		for (i = 3; i < argc; i++)
			mak4_icon_set_add(&names, argv[i]);
		mak4_icon_forget_names(dir, &names);
		vfree(&names);
	} else if (!strcmp(cmd, "update-cached") && argc >= 3) {
		struct mak4_icon_cache_index index;
		int i;

		mak4_icon_cache_index_read(&index);
		for (i = 2; i < argc; i++) {
			char dir[PATH_MAX];
			int updated;

			mak4_icon_normalize_path(argv[i], dir, sizeof(dir));
			updated = mak4_icon_update_fit(dir, 0, &index);
			printf("%s\t%s\n", updated ? "new" : "same", argv[i]);
		}
		mak4_icon_cache_index_free(&index);
	} else if (mak4_icon_dispatch_common(cmd, argc, argv, 1, &status,
	                                     NULL)) {
	} else if (!strcmp(cmd, "status") && argc >= 3) {
		run_status(argc, argv);
	} else if (!strcmp(cmd, "render") && argc >= 3 && argc <= 5) {
		char out[PATH_MAX];
		int sz = argc >= 4 ? parse_size_arg(argv[3]) : 256;
		id icon;

		mak4_icon_normalize_path(argv[2], out, sizeof(out));
		icon = mak4_icon_target_icon(argc == 5 ? argv[4] : "folder",
		                             1);
		mak4_icon_render(icon, out, sz);
		MSG(void, icon, "release");
	} else if (!strcmp(cmd, "inspect") && argc <= 3) {
		mak4_icon_inspect_target(argc == 3 ? argv[2] : "folder");
	} else {
		die("Usage: foldericon-core prepare IMAGE|DIR BACKUP_DIR "
		    "[match|canvas] [TARGET] | update BACKUP_DIR | "
		    "update-cached BACKUP_DIR... | forget BACKUP_DIR NAME... "
		    "| expand BACKUP_DIR... | apply BACKUP_DIR... | restore "
		    "BACKUP_DIR... | verify BACKUP_DIR... | verify-restored "
		    "BACKUP_DIR... | status BACKUP_DIR... | verify-size "
		    "BACKUP_DIR | check-size BACKUP_DIR | render OUTPUT.png "
		    "[SIZE] [TARGET] | inspect [TARGET]\nTARGET: folder "
		    "(default) | type:UTI | app:PATH | PATH");
	}
	objc_autoreleasePoolPop(pool);
	return status;
}
