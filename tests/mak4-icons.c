#include "helpers.h"
#define main mak4_main
#include "../src/mak4.c"
#undef main

static const char *trace_path;

static void
log_invocation(const char *name, int argc, char **argv)
{
	FILE *trace = fopen(
		trace_path ? trace_path : getenv("MAK4_ICONS_TRACE"), "a");
	int i;

	CHECK(trace);
	fprintf(trace, "%s", name);
	for (i = 1; i < argc; i++)
		fprintf(trace, "\t%s", argv[i]);
	fputc('\n', trace);
	CHECK(fclose(trace) == 0);
}

static int
fixture_core(const char *name, int argc, char **argv)
{
	const char *cmd = argc > 1 ? argv[1] : "", *v;
	int i;

	(void)name;
	if (!strcmp(cmd, "prepare")) {
		const char *backup = argv[3];
		char *path, *body;
		mkdir_p(backup);
		path = pathf("%s/fit.txt", backup);
		body = pathf("%s\n%s\n%s\n", argc >= 5 ? argv[4] : "match",
		             argv[2], argc >= 6 ? argv[5] : "folder");
		CHECK(write_text(path, body) == 0);
		free(path);
		free(body);
	} else if (!strcmp(cmd, "status")) {
		v = getenv("MAK4_FIXTURE_STATE");
		for (i = 2; i < argc; i++)
			printf("%s\t%s\n", v ? v : "none", argv[i]);
	} else {
		v = getenv("MAK4_FIXTURE_CORE_STATUS");
		return v ? atoi(v) : 0;
	}
	return 0;
}

static int
fixture(const char *name, int argc, char **argv)
{
	log_invocation(name, argc, argv);
	if (!strcmp(name, "foldericon-core"))
		return fixture_core(name, argc, argv);
	if (!strcmp(name, "mak4-root")) {
		if (argc == 3)
			return 0;
		CHECK(argc > 3);
		execv(argv[3], argv + 3);
		return 127;
	}
	return 0;
}

static void
clear_trace(void)
{
	CHECK(write_text(trace_path, "") == 0);
}

#define CHECK_CMD(fn, want, out, err, rej, ...)                              \
        do {                                                                 \
                char *args_[] = { __VA_ARGS__ };                             \
                clear_trace();                                               \
                check_icon_call((fn), (want), (int)LEN(args_), args_, (out), \
                                (err), (rej));                               \
        } while (0)
#define EXPECT(...) TEST_EXPECT_TRACE(trace_path, __VA_ARGS__)
#define REJECT(...) TEST_REJECT_TRACE(trace_path, __VA_ARGS__)

static void
check_icon_call(int (*fn)(const char *, int, char **), int want, int argc,
                char **argv, const char *want_out, const char *want_err,
                const char *reject_text)
{
	int p_out[2], p_err[2], rc;
	pid_t pid;
	char *out, *err;
	CHECK(pipe(p_out) == 0 && pipe(p_err) == 0);
	pid = fork_checked();
	if (!pid) {
		close(p_out[0]);
		close(p_err[0]);
		CHECK(dup2(p_out[1], STDOUT_FILENO) >= 0 &&
		      dup2(p_err[1], STDERR_FILENO) >= 0);
		close(p_out[1]);
		close(p_err[1]);
		rc = fn(root, argc, argv);
		fflush(NULL);
		_exit(rc);
	}
	close(p_out[1]);
	close(p_err[1]);
	out = read_descriptor(p_out[0], 1);
	err = read_descriptor(p_err[0], 1);
	close(p_out[0]);
	close(p_err[0]);
	CHECK(wait_status(pid) == want);
	CHECK(want_out ? strstr(out, want_out) != NULL : !*out);
	CHECK(want_err ? strstr(err, want_err) != NULL : !*err);
	if (reject_text)
		CHECK(!strstr(out, reject_text) && !strstr(err, reject_text));
	free(out);
	free(err);
}

static void
check_applied_rejected(const char *base, const char *subdir, const char *fit,
                       int argc, char **args)
{
	char *dir = pathf("%s/%s", base, subdir);

	test_write_textf(dir, "fit.txt", fit);
	clear_trace();
	check_icon_call(folder_icon, 1, argc, args, NULL,
	                "Run mak4 -t --folder restore on it first.", "update");
	EXPECT("foldericon-core\tstatus\t");
	REJECT("foldericon-core\tprepare");
	remove_tree(dir);
	free(dir);
}

int
main(int argc, char **argv)
{
	char tmp[PATH_MAX], binary[PATH_MAX], data_dir[PATH_MAX];
	char *trace, *killall, *image, *other, *resolved;
	const char *name = strrchr(argv[0], '/');
	const char *tools[] = { "build/foldericon-core", "build/mak4-root",
	                        "build/killall" };
	const char *usage =
		"usage: mak4 -t --folder [set | restore | -s] [<args>]";
	const char *no_refresh = "Run mak4 -t --folder refresh";
	struct {
		int want, argc;
		char *argv[5];
	} bad_folder[] = {
		{ 2, 1, { "bogus" } },
		{ 2, 2, { "bogus", "-h" } },
		{ 2, 3, { "set", "--fit", "bad" } },
		{ 2, 2, { "set", "--fit" } },
		{ 2, 2, { "set", "--for" } },
		{ 2, 2, { "set", "--bogus" } },
		{ 2, 4, { "set", "A", "B", "C" } },
		{ 2, 3, { "set", "--for", "type:Y" } },
		{ 2, 1, { "restore" } },
		{ 2, 3, { "restore", "A", "B" } },
		{ 2, 3, { "-s", "A", "B" } },
		{ 2, 1, { "update" } },
		{ 2, 1, { "verify" } },
		{ 2, 1, { "verify-size" } },
		{ 2, 1, { "inspect" } },
		{ 2, 1, { "render" } },
		{ 2, 1, { "refresh" } },
	};
	size_t i;

	name = name ? name + 1 : argv[0];
	if (getenv("MAK4_ICONS_TRACE"))
		return fixture(name, argc, argv);
	CHECK(realpath(argv[0], binary));
	test_mkdtemp(tmp, sizeof(tmp), "mak4-icons");
	root = tmp;
	trace = pathf("%s/trace", tmp);
	killall = pathf("%s/build/killall", tmp);
	trace_path = trace;
	test_symlink_tools(binary, tmp, tools, LEN(tools));
	snprintf(data_dir, sizeof(data_dir), "%s/data", tmp);
	CHECK(!setenv("MAK4_ROOT", tmp, 1) &&
	      !setenv("MAK4_DATA_DIR", data_dir, 1) &&
	      !setenv("MAK4_ICONS_TRACE", trace, 1) &&
	      !setenv("MAK4_KILLALL", killall, 1));
	free(killall);
	unsetenv("MAK4_ADMIN_REFUSED");
	unsetenv("MAK4_FIXTURE_STATE");
	unsetenv("MAK4_FIXTURE_CORE_STATUS");

	image = pathf("%s/icon art.png", tmp);
	test_write_text(image, "x");

	CHECK_CMD(folder_icon, 0, usage, NULL, "macOS 14.5", "-h");
	CHECK_CMD(folder_icon, 0, usage, NULL, "macOS 14.5", "set", "-h");
	CHECK_CMD(folder_icon, 0, usage, NULL, "macOS 14.5", "restore", "-h");
	CHECK_CMD(folder_icon, 0, usage, NULL, "macOS 14.5", "-s", "-h");
	clear_trace();
	for (i = 0; i < LEN(bad_folder); i++)
		check_icon_call(folder_icon, bad_folder[i].want,
		                bad_folder[i].argc, bad_folder[i].argv, NULL,
		                "(see 'mak4 -t --folder -h')", NULL);
	REJECT("foldericon-core");

	clear_trace();
	check_icon_call(folder_icon, 0, 0, NULL, NULL, NULL, NULL);
	EXPECT("foldericon-core\tinspect\tfolder\n");
	CHECK_CMD(folder_icon, 0, NULL, NULL, NULL, "-s");
	EXPECT("foldericon-core\tinspect\tfolder\n");
	CHECK_CMD(folder_icon, 0, NULL, NULL, NULL, "-s",
	          "type:com.apple.trash-full");
	EXPECT("foldericon-core\tinspect\ttype:com.apple.trash-full\n");

	{
		char *primary_b = pathf("%s/data/backups", tmp);
		char *legacy_b = pathf("%s/backups", tmp);

		setenv("MAK4_FIXTURE_STATE", "applied", 1);
		check_applied_rejected(primary_b, "applied folder",
		                       "match\n/image\nfolder\n", 1,
		                       (char *[]){ "set" });
		check_applied_rejected(
			primary_b, "applied type",
			"match\n/image\ntype:com.apple.trash-full\n", 4,
			(char *[]){ "set", "--for",
			            "type:com.apple.trash-full", image });
		check_applied_rejected(legacy_b, "legacy", "match\n/image\n",
		                       2, (char *[]){ "set", image });
		unsetenv("MAK4_FIXTURE_STATE");
		free(primary_b);
		free(legacy_b);
	}

	CHECK_CMD(folder_icon, 0, "Applied. Keep this backup to undo: ", NULL,
	          no_refresh, "set");
	EXPECT("foldericon-core\tprepare\t%s/assets/icons/places/folder\t%s/"
	       "data/backups/",
	       tmp, tmp);
	EXPECT("\tmatch\tfolder\n");
	EXPECT("foldericon-core\tapply\t");
	EXPECT("foldericon-core\tverify\t");
	EXPECT("killall\t-u\t");
	EXPECT("\tDock\tFinder\n");

	other = pathf("%s/backups/canvas type", tmp);
	CHECK_CMD(folder_icon, 0, "Applied. Keep this backup to undo: ", NULL,
	          no_refresh, "set", "--fit=canvas",
	          "--for=type:com.apple.trash-full", image, other);
	resolved = realpath(other, NULL);
	CHECK(resolved);
	EXPECT("foldericon-core\tprepare\t%s\t%s\tcanvas\ttype:com.apple."
	       "trash-full\n",
	       image, other);
	EXPECT("foldericon-core\tapply\t%s\n", resolved);
	EXPECT("foldericon-core\tverify\t%s\n", resolved);
	EXPECT("killall\t-u\t");
	EXPECT("\tDock\tFinder\n");

	CHECK_CMD(folder_icon, 0, NULL, NULL, NULL, "-s", other);
	EXPECT("foldericon-core\tinspect\t%s\n", other);
	test_write_textf(other, "manifest.tsv", "");
	CHECK_CMD(folder_icon, 0, NULL, NULL, NULL, "-s", other);
	EXPECT("foldericon-core\tverify\t%s\n", resolved);

	CHECK_CMD(folder_icon, 0, "Restored surviving cache entries.", NULL,
	          no_refresh, "restore", other);
	EXPECT("foldericon-core\trestore\t%s\n", resolved);
	EXPECT("killall\t-u\t");
	EXPECT("\tDock\tFinder\n");
	free(resolved);
	free(other);

	remove_tree(tmp);
	free(image);
	free(trace);
	puts("PASS: folder icon dispatch, backups and elevation");
	return 0;
}
