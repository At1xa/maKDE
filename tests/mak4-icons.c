#include "helpers.h"
#define main mak4_main
#include "../src/mak4.c"
#undef main

static const char *trace_path;

static void log_invocation(const char *name, int argc, char **argv) {
	FILE *trace = fopen(trace_path ? trace_path : getenv("MAK4_ICONS_TRACE"), "a");
	CHECK(trace);
	fprintf(trace, "%s", name);
	for (int i = 1; i < argc; i++) fprintf(trace, "\t%s", argv[i]);
	fputc('\n', trace);
	CHECK(fclose(trace) == 0);
}

static int fixture_core(const char *name, int argc, char **argv) {
	const char *cmd = argc > 1 ? argv[1] : "", *v;
	if (!strcmp(cmd, "prepare")) {
		const char *backup = !strcmp(name, "appicon-core") ? argv[4] : argv[3];
		char *path, *body;
		mkdir_p(backup);
		if (!strcmp(name, "appicon-core")) {
			path = pathf("%s/app.txt", backup);
			body = pathf("%s\n", argv[2]);
		} else {
			path = pathf("%s/fit.txt", backup);
			body = pathf("%s\n%s\n%s\n", argc >= 5 ? argv[4] : "match", argv[2], argc >= 6 ? argv[5] : "folder");
		}
		CHECK(write_text(path, body) == 0);
		free(path); free(body);
	} else if (!strcmp(cmd, "reset-list")) {
		v = getenv("MAK4_FIXTURE_NAMES");
		fputs(v ? v : "one\ntwo\n", stdout);
	} else if (!strcmp(cmd, "status")) {
		v = getenv("MAK4_FIXTURE_STATE");
		for (int i = 2; i < argc; i++) printf("%s\t%s\n", v ? v : "none", argv[i]);
	} else {
		v = getenv(!strcmp(cmd, "update") ? "MAK4_FIXTURE_UPDATE_STATUS" : "MAK4_FIXTURE_CORE_STATUS");
		return v ? atoi(v) : 0;
	}
	return 0;
}

static int fixture(const char *name, int argc, char **argv) {
	log_invocation(name, argc, argv);
	if (!strcmp(name, "appicon-core") || !strcmp(name, "foldericon-core")) return fixture_core(name, argc, argv);
	if (!strcmp(name, "mak4-root")) {
		if (argc == 3) return 0;
		CHECK(argc > 3);
		execv(argv[3], argv + 3);
		return 127;
	}
	return 0;
}

static void clear_trace(void) { CHECK(write_text(trace_path, "") == 0); }

#define RUN_CMD(fn, want, ...) do { \
	char *args_[] = { __VA_ARGS__ }; clear_trace(); \
	CHECK((fn)(root, (int)LEN(args_), args_) == (want)); \
} while (0)
#define EXPECT(...) TEST_EXPECT_TRACE(trace_path, __VA_ARGS__)
#define REJECT(...) TEST_REJECT_TRACE(trace_path, __VA_ARGS__)

static void check_icon_call(int (*fn)(const char *, int, char **), int want, int argc, char **argv,
    const char *want_out, const char *want_err, const char *reject_text) {
	int p_out[2], p_err[2], rc;
	pid_t pid;
	char *out, *err;
	CHECK(pipe(p_out) == 0 && pipe(p_err) == 0);
	pid = fork_checked();
	if (!pid) {
		close(p_out[0]); close(p_err[0]);
		CHECK(dup2(p_out[1], STDOUT_FILENO) >= 0 && dup2(p_err[1], STDERR_FILENO) >= 0);
		close(p_out[1]); close(p_err[1]);
		rc = fn(root, argc, argv);
		fflush(NULL);
		_exit(rc);
	}
	close(p_out[1]); close(p_err[1]);
	out = read_descriptor(p_out[0], 1); err = read_descriptor(p_err[0], 1);
	close(p_out[0]); close(p_err[0]);
	CHECK(wait_status(pid) == want);
	CHECK(want_out ? strstr(out, want_out) != NULL : !*out);
	CHECK(want_err ? strstr(err, want_err) != NULL : !*err);
	if (reject_text) CHECK(!strstr(out, reject_text) && !strstr(err, reject_text));
	free(out); free(err);
}

static void check_applied_rejected(const char *base, const char *subdir, const char *fit, int argc, char **args) {
	char *dir = pathf("%s/%s", base, subdir);
	test_write_textf(dir, "fit.txt", fit);
	clear_trace();
	CHECK(folder_icon(root, argc, args) == 1);
	EXPECT("foldericon-core\tstatus\t");
	REJECT("foldericon-core\tprepare");
	remove_tree(dir);
	free(dir);
}

int main(int argc, char **argv) {
	char tmp[PATH_MAX], binary[PATH_MAX], data_dir[PATH_MAX];
	char *trace, *killall, *app, *image, *profile, *output, *backup, *other;
	const char *name = strrchr(argv[0], '/');
	const char *tools[] = {"build/appicon-core", "build/foldericon-core", "build/mak4-root", "build/killall"};
	struct { int want, argc; char *argv[6]; } bad_app[] = {
		{2, 1, {"bogus"}}, {2, 2, {"bogus", "-h"}}, {2, 5, {"set", "--size", "bogus", "APP", "IMAGE"}},
		{2, 2, {"set", "--size"}}, {2, 2, {"set", "--bogus"}}, {2, 2, {"set", "APP"}},
		{2, 5, {"set", "A", "B", "C", "D"}}, {2, 1, {"reset"}}, {2, 1, {"update"}}, {2, 1, {"restore"}},
		{2, 2, {"refresh", "extra"}}, {2, 1, {"verify"}}, {2, 1, {"inspect"}}, {2, 2, {"render", "APP"}},
	};
	struct { int want, argc; char *argv[5]; } bad_folder[] = {
		{2, 1, {"bogus"}}, {2, 2, {"bogus", "-h"}}, {2, 3, {"set", "--fit", "bad"}},
		{2, 2, {"set", "--fit"}}, {2, 2, {"set", "--for"}}, {2, 2, {"set", "--bogus"}},
		{2, 4, {"set", "A", "B", "C"}}, {2, 3, {"set", "--for", "type:Y"}}, {2, 1, {"update"}},
		{2, 1, {"restore"}}, {2, 2, {"refresh", "extra"}}, {2, 1, {"verify"}},
		{2, 3, {"inspect", "A", "B"}}, {2, 1, {"render"}},
	};

	name = name ? name + 1 : argv[0];
	if (getenv("MAK4_ICONS_TRACE")) return fixture(name, argc, argv);
	CHECK(realpath(argv[0], binary));
	test_mkdtemp(tmp, sizeof(tmp), "mak4-icons");
	root = tmp;
	trace = pathf("%s/trace", tmp); killall = pathf("%s/build/killall", tmp);
	trace_path = trace;
	test_symlink_tools(binary, tmp, tools, LEN(tools));
	snprintf(data_dir, sizeof(data_dir), "%s/data", tmp);
	CHECK(!setenv("MAK4_ROOT", tmp, 1) &&
	    !setenv("MAK4_DATA_DIR", data_dir, 1) &&
	    !setenv("MAK4_ICONS_TRACE", trace, 1) && !setenv("MAK4_KILLALL", killall, 1));
	free(killall);
	unsetenv("MAK4_ADMIN_REFUSED"); unsetenv("MAK4_FIXTURE_STATE");
	unsetenv("MAK4_FIXTURE_UPDATE_STATUS"); unsetenv("MAK4_FIXTURE_CORE_STATUS");
	setenv("MAK4_FIXTURE_NAMES", "one\ntwo\n", 1);

	app = pathf("%s/My App.app", tmp); image = pathf("%s/icon art.png", tmp);
	profile = pathf("%s/profiles/macos14-settings.tsv", tmp); output = pathf("%s/rendered art.png", tmp);
	mkdir_p(app);
	test_write_text(image, "x");

	clear_trace();
	check_icon_call(app_icon, 1, 0, NULL, NULL, "usage: mak4 app-icon <command>", "macOS 14.5");
	check_icon_call(app_icon, 0, 1, (char *[]){"-h"}, "usage: mak4 app-icon <command>", NULL, "macOS 14.5");
	check_icon_call(app_icon, 0, 1, (char *[]){"--help"}, "usage: mak4 app-icon <command>", NULL, "macOS 14.5");
	check_icon_call(app_icon, 0, 2, (char *[]){"set", "-h"}, "usage: mak4 app-icon <command>", NULL, "macOS 14.5");
	for (size_t i = 0; i < LEN(bad_app); i++)
		check_icon_call(app_icon, bad_app[i].want, bad_app[i].argc, bad_app[i].argv, NULL, "(see 'mak4 app-icon -h')", NULL);
	REJECT("appicon-core\t");

	backup = pathf("%s/backups/large with space", tmp);
	RUN_CMD(app_icon, 0, "set", app, image, backup);
	EXPECT("appicon-core\tprepare\t%s\t%s\t%s\tlarge\n", app, image, backup);
	EXPECT("appicon-core\tapply\t%s\n", backup);
	EXPECT("appicon-core\tverify\t%s\n", backup);
	free(backup);

	backup = pathf("%s/backups/small", tmp);
	RUN_CMD(app_icon, 0, "set", "--size", "small", app, image, backup);
	EXPECT("appicon-core\tprepare\t%s\t%s\t%s\tsmall\t%s\n", app, image, backup, profile);

	other = pathf("%s/backups/match", tmp);
	RUN_CMD(app_icon, 0, "set", "--size=match", app, image, other);
	EXPECT("appicon-core\tprepare\t%s\t%s\t%s\tmatch\n", app, image, other);
	free(other);

	other = pathf("%s/backups/cancelled", tmp);
	CHECK(setenv("MAK4_ADMIN_REFUSED", "1", 1) == 0);
	RUN_CMD(app_icon, 1, "set", app, image, other);
	unsetenv("MAK4_ADMIN_REFUSED");
	EXPECT("appicon-core\tprepare\t"); REJECT("appicon-core\tapply\t");
	free(other);

	CHECK(setenv("MAK4_FIXTURE_UPDATE_STATUS", "3", 1) == 0);
	RUN_CMD(app_icon, 0, "update", backup);
	EXPECT("appicon-core\tupdate\t%s\n", backup); REJECT("appicon-core\tapply\t");
	CHECK(setenv("MAK4_FIXTURE_UPDATE_STATUS", "4", 1) == 0);
	RUN_CMD(app_icon, 4, "update", backup);
	REJECT("appicon-core\tapply\t");
	CHECK(setenv("MAK4_FIXTURE_UPDATE_STATUS", "0", 1) == 0);
	RUN_CMD(app_icon, 0, "update", backup);
	EXPECT("appicon-core\tapply\t"); EXPECT("appicon-core\tverify\t");
	unsetenv("MAK4_FIXTURE_UPDATE_STATUS");

	RUN_CMD(app_icon, 0, "restore", backup); EXPECT("appicon-core\trestore\t%s\n", backup);
	RUN_CMD(app_icon, 0, "verify", backup); EXPECT("appicon-core\tverify\t%s\n", backup);
	RUN_CMD(app_icon, 0, "verify-size", backup); EXPECT("appicon-core\tverify-size\t%s\n", backup);
	free(backup);
	RUN_CMD(app_icon, 0, "inspect", app); EXPECT("appicon-core\tinspect\t%s\n", app);
	RUN_CMD(app_icon, 0, "render", app, output); EXPECT("appicon-core\trender\t%s\t%s\n", app, output);

	RUN_CMD(app_icon, 0, "reset", app);
	EXPECT("appicon-core\treset-list\t"); EXPECT("appicon-core\treset-delete\tone\ttwo\n");
	EXPECT("killall\t-u\t"); EXPECT("\tDock\tFinder\n");
	setenv("MAK4_FIXTURE_NAMES", "", 1);
	RUN_CMD(app_icon, 1, "reset", app); REJECT("reset-delete");
	unsetenv("MAK4_FIXTURE_NAMES");

	clear_trace();
	check_icon_call(folder_icon, 1, 0, NULL, NULL, "usage: mak4 folder-icon <command>", "macOS 14.5");
	check_icon_call(folder_icon, 0, 1, (char *[]){"-h"}, "usage: mak4 folder-icon <command>", NULL, "macOS 14.5");
	check_icon_call(folder_icon, 0, 1, (char *[]){"--help"}, "usage: mak4 folder-icon <command>", NULL, "macOS 14.5");
	check_icon_call(folder_icon, 0, 2, (char *[]){"set", "--help"}, "usage: mak4 folder-icon <command>", NULL, "macOS 14.5");
	for (size_t i = 0; i < LEN(bad_folder); i++)
		check_icon_call(folder_icon, bad_folder[i].want, bad_folder[i].argc, bad_folder[i].argv, NULL,
		    "(see 'mak4 folder-icon -h')", NULL);
	REJECT("foldericon-core\tprepare");

	{
		char *primary_b = pathf("%s/data/backups", tmp);
		char *legacy_b = pathf("%s/backups", tmp);

		setenv("MAK4_FIXTURE_STATE", "applied", 1);
		check_applied_rejected(primary_b, "applied folder",
		    "match\n/image\nfolder\n", 1, (char *[]){"set"});
		check_applied_rejected(primary_b, "applied type",
		    "match\n/image\ntype:com.apple.trash-full\n", 4,
		    (char *[]){"set", "--for", "type:com.apple.trash-full", image});
		check_applied_rejected(legacy_b, "legacy",
		    "match\n/image\n", 2, (char *[]){"set", image});
		unsetenv("MAK4_FIXTURE_STATE");
		free(primary_b);
		free(legacy_b);
	}

	RUN_CMD(folder_icon, 0, "set");
	EXPECT("foldericon-core\tprepare\t%s/assets/icons/places/folder\t%s/data/backups/", tmp, tmp);
	EXPECT("\tmatch\tfolder\n"); EXPECT("foldericon-core\tapply\t"); EXPECT("foldericon-core\tverify\t");

	other = pathf("%s/backups/canvas type", tmp);
	RUN_CMD(folder_icon, 0, "set", "--fit=canvas", "--for=type:com.apple.trash-full", image, other);
	EXPECT("foldericon-core\tprepare\t%s\t%s\tcanvas\ttype:com.apple.trash-full\n", image, other);

	CHECK(setenv("MAK4_FIXTURE_UPDATE_STATUS", "3", 1) == 0);
	RUN_CMD(folder_icon, 0, "update", other);
	EXPECT("foldericon-core\tupdate\t%s\n", other); REJECT("foldericon-core\tapply\t");
	unsetenv("MAK4_FIXTURE_UPDATE_STATUS");

	RUN_CMD(folder_icon, 0, "restore", other); EXPECT("foldericon-core\trestore\t%s\n", other);
	RUN_CMD(folder_icon, 0, "verify", other); EXPECT("foldericon-core\tverify\t%s\n", other);
	RUN_CMD(folder_icon, 0, "verify-size", other); EXPECT("foldericon-core\tverify-size\t%s\n", other);
	free(other);

	RUN_CMD(folder_icon, 0, "inspect"); EXPECT("foldericon-core\tinspect\tfolder\n");
	RUN_CMD(folder_icon, 0, "inspect", "type:com.apple.trash-full");
	EXPECT("foldericon-core\tinspect\ttype:com.apple.trash-full\n");

	RUN_CMD(folder_icon, 0, "render", output); EXPECT("foldericon-core\trender\t%s\n", output);
	RUN_CMD(folder_icon, 0, "render", output, "512", "type:com.apple.trash-full");
	EXPECT("foldericon-core\trender\t%s\t512\ttype:com.apple.trash-full\n", output);

	RUN_CMD(folder_icon, 0, "refresh"); EXPECT("killall\t-u\t"); EXPECT("\tDock\tFinder\n");

	remove_tree(tmp);
	free(app); free(image); free(profile); free(output); free(trace);
	puts("PASS: app and folder icon dispatch, backups and elevation");
	return 0;
}
