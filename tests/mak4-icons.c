#define main mak4_main
#include "../src/mak4.c"
#undef main

#define CHECK(e) do { \
        if (!(e)) { \
                fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #e); \
                exit(1); \
        } \
} while (0)

static const char *trace_path;

static void
log_invocation(const char *name, int argc, char **argv)
{
	const char *path = trace_path ? trace_path
	                              : getenv("MAK4_ICONS_TRACE");
	FILE *trace = fopen(path, "a");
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
	const char *command = argc > 1 ? argv[1] : "";
	const char *value;
	char *path, *body;
	int i;

	if (!strcmp(command, "prepare")) {
		const char *backup = !strcmp(name, "appicon-core") ? argv[4]
		                                                   : argv[3];

		mkdir_p(backup);
		if (!strcmp(name, "appicon-core")) {
			path = pathf("%s/app.txt", backup);
			body = pathf("%s\n", argv[2]);
		} else {
			path = pathf("%s/fit.txt", backup);
			body = pathf("%s\n%s\n%s\n",
			             argc >= 5 ? argv[4] : "match", argv[2],
			             argc >= 6 ? argv[5] : "folder");
		}
		CHECK(write_text(path, body) == 0);
		free(path);
		free(body);
	} else if (!strcmp(command, "reset-list")) {
		value = getenv("MAK4_FIXTURE_NAMES");
		fputs(value ? value : "one\ntwo\n", stdout);
	} else if (!strcmp(command, "status")) {
		value = getenv("MAK4_FIXTURE_STATE");
		if (!value)
			value = "none";
		for (i = 2; i < argc; i++)
			printf("%s\t%s\n", value, argv[i]);
	} else if (!strcmp(command, "update")) {
		value = getenv("MAK4_FIXTURE_UPDATE_STATUS");
		return value ? atoi(value) : 0;
	} else {
		value = getenv("MAK4_FIXTURE_CORE_STATUS");
		return value ? atoi(value) : 0;
	}
	return 0;
}

static int
fixture(const char *name, int argc, char **argv)
{
	log_invocation(name, argc, argv);
	if (!strcmp(name, "appicon-core") || !strcmp(name, "foldericon-core"))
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
link_fixture(const char *binary, const char *path)
{
	char *copy = copy_string(path);

	mkdir_p(dirname(copy));
	free(copy);
	CHECK(symlink(binary, path) == 0);
}

static void
clear_trace(void)
{
	CHECK(write_text(trace_path, "") == 0);
}

static void
expect(const char *needle)
{
	char *text = read_text(trace_path);

	CHECK(text);
	if (!strstr(text, needle)) {
		fprintf(stderr, "missing trace: %s\n%s", needle, text);
		exit(1);
	}
	free(text);
}

static void
reject(const char *needle)
{
	char *text = read_text(trace_path);

	CHECK(text);
	if (strstr(text, needle)) {
		fprintf(stderr, "unexpected trace: %s\n%s", needle, text);
		exit(1);
	}
	free(text);
}

int
main(int argc, char **argv)
{
	char tmp[] = "/private/tmp/mak4-icons.XXXXXX";
	char binary[PATH_MAX];
	const char *name = strrchr(argv[0], '/');
	char *trace, *app, *image, *backup, *other, *profile, *output, *line;
	char *path, *fit;
	char *bad[] = {"set", "--size", "bogus", "APP", "IMAGE"};
	char *bare[] = {"set", "--size"};
	char *unknown[] = {"set", "--bogus"};
	char *few[] = {"set", "APP"};
	char *many[] = {"set", "A", "B", "C", "D"};
	char *bogus[] = {"bogus"};
	char *help[] = {"--help"};

	name = name ? name + 1 : argv[0];
	if (getenv("MAK4_ICONS_TRACE"))
		return fixture(name, argc, argv);
	CHECK(realpath(argv[0], binary));
	CHECK(mkdtemp(tmp));
	root = tmp;
	CHECK(setenv("MAK4_ROOT", tmp, 1) == 0);
	CHECK(setenv("MAK4_BUILT", "1", 1) == 0);
	trace = pathf("%s/trace", tmp);
	CHECK(setenv("MAK4_ICONS_TRACE", trace, 1) == 0);
	trace_path = trace;
	path = pathf("%s/build", tmp);
	mkdir_p(path);
	free(path);
	path = pathf("%s/build/appicon-core", tmp);
	link_fixture(binary, path);
	free(path);
	path = pathf("%s/build/foldericon-core", tmp);
	link_fixture(binary, path);
	free(path);
	path = pathf("%s/build/mak4-root", tmp);
	link_fixture(binary, path);
	free(path);
	path = pathf("%s/build/killall", tmp);
	link_fixture(binary, path);
	CHECK(setenv("MAK4_KILLALL", path, 1) == 0);
	free(path);
	unsetenv("MAK4_ADMIN_REFUSED");
	unsetenv("MAK4_FIXTURE_STATE");
	unsetenv("MAK4_FIXTURE_UPDATE_STATUS");
	unsetenv("MAK4_FIXTURE_CORE_STATUS");
	setenv("MAK4_FIXTURE_NAMES", "one\ntwo\n", 1);

	app = pathf("%s/My App.app", tmp);
	mkdir_p(app);
	image = pathf("%s/icon art.png", tmp);
	CHECK(write_text(image, "x") == 0);
	profile = pathf("%s/profiles/macos14-settings.tsv", tmp);
	output = pathf("%s/rendered art.png", tmp);

	clear_trace();
	CHECK(app_icon(root, 0, NULL) == 0);
	CHECK(app_icon(root, 1, help) == 0);
	CHECK(app_icon(root, 1, bogus) == 2);
	CHECK(app_icon(root, LEN(bad), bad) == 2);
	CHECK(app_icon(root, LEN(bare), bare) == 2);
	CHECK(app_icon(root, LEN(unknown), unknown) == 2);
	CHECK(app_icon(root, LEN(few), few) == 2);
	CHECK(app_icon(root, LEN(many), many) == 2);
	reject("appicon-core\t");

	backup = pathf("%s/backups/large with space", tmp);
	clear_trace();
	{
		char *args[] = {"set", app, image, backup};

		CHECK(app_icon(root, LEN(args), args) == 0);
	}
	line = pathf("appicon-core\tprepare\t%s\t%s\t%s\tlarge\n", app, image,
	             backup);
	expect(line);
	free(line);
	line = pathf("appicon-core\tapply\t%s\n", backup);
	expect(line);
	free(line);
	line = pathf("appicon-core\tverify\t%s\n", backup);
	expect(line);
	free(line);

	other = pathf("%s/backups/small", tmp);
	clear_trace();
	{
		char *args[] = {"set", "--size", "small", app, image, other};

		CHECK(app_icon(root, LEN(args), args) == 0);
	}
	line = pathf("appicon-core\tprepare\t%s\t%s\t%s\tsmall\t%s\n", app,
	             image, other, profile);
	expect(line);
	free(line);

	backup = other;
	other = pathf("%s/backups/match", tmp);
	clear_trace();
	{
		char *args[] = {"set", "--size=match", app, image, other};

		CHECK(app_icon(root, LEN(args), args) == 0);
	}
	line = pathf("appicon-core\tprepare\t%s\t%s\t%s\tmatch\n", app, image,
	             other);
	expect(line);
	free(line);

	other = pathf("%s/backups/cancelled", tmp);
	clear_trace();
	CHECK(setenv("MAK4_ADMIN_REFUSED", "1", 1) == 0);
	{
		char *args[] = {"set", app, image, other};

		CHECK(app_icon(root, LEN(args), args) == 1);
	}
	unsetenv("MAK4_ADMIN_REFUSED");
	expect("appicon-core\tprepare\t");
	reject("appicon-core\tapply\t");

	clear_trace();
	CHECK(setenv("MAK4_FIXTURE_UPDATE_STATUS", "3", 1) == 0);
	{
		char *args[] = {"update", backup};

		CHECK(app_icon(root, LEN(args), args) == 0);
	}
	line = pathf("appicon-core\tupdate\t%s\n", backup);
	expect(line);
	free(line);
	reject("appicon-core\tapply\t");
	CHECK(setenv("MAK4_FIXTURE_UPDATE_STATUS", "4", 1) == 0);
	{
		char *args[] = {"update", backup};

		CHECK(app_icon(root, LEN(args), args) == 4);
	}
	reject("appicon-core\tapply\t");
	CHECK(setenv("MAK4_FIXTURE_UPDATE_STATUS", "0", 1) == 0);
	clear_trace();
	{
		char *args[] = {"update", backup};

		CHECK(app_icon(root, LEN(args), args) == 0);
	}
	expect("appicon-core\tapply\t");
	expect("appicon-core\tverify\t");
	unsetenv("MAK4_FIXTURE_UPDATE_STATUS");

	clear_trace();
	{
		char *args[] = {"restore", backup};

		CHECK(app_icon(root, LEN(args), args) == 0);
	}
	line = pathf("appicon-core\trestore\t%s\n", backup);
	expect(line);
	free(line);

	clear_trace();
	{
		char *args[] = {"verify", backup};

		CHECK(app_icon(root, LEN(args), args) == 0);
	}
	line = pathf("appicon-core\tverify\t%s\n", backup);
	expect(line);
	free(line);
	clear_trace();
	{
		char *args[] = {"verify-size", backup};

		CHECK(app_icon(root, LEN(args), args) == 0);
	}
	line = pathf("appicon-core\tverify-size\t%s\n", backup);
	expect(line);
	free(line);
	clear_trace();
	{
		char *args[] = {"inspect", app};

		CHECK(app_icon(root, LEN(args), args) == 0);
	}
	line = pathf("appicon-core\tinspect\t%s\n", app);
	expect(line);
	free(line);
	clear_trace();
	{
		char *args[] = {"render", app, output};

		CHECK(app_icon(root, LEN(args), args) == 0);
	}
	line = pathf("appicon-core\trender\t%s\t%s\n", app, output);
	expect(line);
	free(line);

	clear_trace();
	{
		char *args[] = {"reset", app};

		CHECK(app_icon(root, LEN(args), args) == 0);
	}
	expect("appicon-core\treset-list\t");
	expect("appicon-core\treset-delete\tone\ttwo\n");
	expect("killall\t-u\t");
	expect("\tDock\tFinder\n");
	setenv("MAK4_FIXTURE_NAMES", "", 1);
	clear_trace();
	{
		char *args[] = {"reset", app};

		CHECK(app_icon(root, LEN(args), args) == 1);
	}
	reject("reset-delete");
	unsetenv("MAK4_FIXTURE_NAMES");

	clear_trace();
	CHECK(folder_icon(root, 0, NULL) == 0);
	CHECK(folder_icon(root, 1, help) == 0);
	CHECK(folder_icon(root, 1, bogus) == 2);
	reject("foldericon-core\t");

	{
		char *args[] = {"set", "--fit", "bad"};

		CHECK(folder_icon(root, LEN(args), args) == 2);
	}
	{
		char *args[] = {"set", "--fit"};

		CHECK(folder_icon(root, LEN(args), args) == 2);
	}
	{
		char *args[] = {"set", "--for"};

		CHECK(folder_icon(root, LEN(args), args) == 2);
	}
	{
		char *args[] = {"set", "--bogus"};

		CHECK(folder_icon(root, LEN(args), args) == 2);
	}
	{
		char *args[] = {"set", "A", "B", "C"};

		CHECK(folder_icon(root, LEN(args), args) == 2);
	}
	{
		char *args[] = {"set", "--for", "type:Y"};

		CHECK(folder_icon(root, LEN(args), args) == 2);
		reject("foldericon-core\tprepare");
	}

	path = pathf("%s/backups/applied folder", tmp);
	mkdir_p(path);
	fit = pathf("%s/fit.txt", path);
	CHECK(write_text(fit, "match\n/image\nfolder\n") == 0);
	free(fit);
	free(path);
	setenv("MAK4_FIXTURE_STATE", "applied", 1);
	clear_trace();
	{
		char *args[] = {"set"};

		CHECK(folder_icon(root, LEN(args), args) == 1);
	}
	expect("foldericon-core\tstatus\t");
	reject("foldericon-core\tprepare");
	remove_tree(pathf("%s/backups/applied folder", tmp));

	path = pathf("%s/backups/applied type", tmp);
	mkdir_p(path);
	fit = pathf("%s/fit.txt", path);
	CHECK(write_text(fit,
	                 "match\n/image\ntype:com.apple.trash-full\n") ==
	      0);
	free(fit);
	free(path);
	clear_trace();
	{
		char *args[] = {"set", "--for", "type:com.apple.trash-full",
		                image};

		CHECK(folder_icon(root, LEN(args), args) == 1);
	}
	reject("foldericon-core\tprepare");
	remove_tree(pathf("%s/backups/applied type", tmp));

	path = pathf("%s/backups/legacy", tmp);
	mkdir_p(path);
	fit = pathf("%s/fit.txt", path);
	CHECK(write_text(fit, "match\n/image\n") == 0);
	free(fit);
	free(path);
	clear_trace();
	{
		char *args[] = {"set", image};

		CHECK(folder_icon(root, LEN(args), args) == 1);
	}
	reject("foldericon-core\tprepare");
	remove_tree(pathf("%s/backups/legacy", tmp));
	unsetenv("MAK4_FIXTURE_STATE");

	clear_trace();
	{
		char *args[] = {"set"};

		CHECK(folder_icon(root, LEN(args), args) == 0);
	}
	line = pathf("foldericon-core\tprepare\t%s/assets/oxygen/places/folder"
	             "\t",
	             tmp);
	expect(line);
	free(line);
	expect("\tmatch\tfolder\n");
	expect("foldericon-core\tapply\t");
	expect("foldericon-core\tverify\t");

	other = pathf("%s/backups/canvas type", tmp);
	clear_trace();
	{
		char *args[] = {"set", "--fit=canvas",
		                "--for=type:com.apple.trash-full", image,
		                other};

		CHECK(folder_icon(root, LEN(args), args) == 0);
	}
	line = pathf("foldericon-core\tprepare\t%s\t%s\tcanvas\t"
	             "type:com.apple.trash-full\n",
	             image, other);
	expect(line);
	free(line);

	clear_trace();
	CHECK(setenv("MAK4_FIXTURE_UPDATE_STATUS", "3", 1) == 0);
	{
		char *args[] = {"update", other};

		CHECK(folder_icon(root, LEN(args), args) == 0);
	}
	line = pathf("foldericon-core\tupdate\t%s\n", other);
	expect(line);
	free(line);
	reject("foldericon-core\tapply\t");
	unsetenv("MAK4_FIXTURE_UPDATE_STATUS");

	clear_trace();
	{
		char *args[] = {"restore", other};

		CHECK(folder_icon(root, LEN(args), args) == 0);
	}
	line = pathf("foldericon-core\trestore\t%s\n", other);
	expect(line);
	free(line);

	clear_trace();
	{
		char *args[] = {"verify", other};

		CHECK(folder_icon(root, LEN(args), args) == 0);
	}
	line = pathf("foldericon-core\tverify\t%s\n", other);
	expect(line);
	free(line);
	clear_trace();
	{
		char *args[] = {"verify-size", other};

		CHECK(folder_icon(root, LEN(args), args) == 0);
	}
	line = pathf("foldericon-core\tverify-size\t%s\n", other);
	expect(line);
	free(line);

	clear_trace();
	{
		char *args[] = {"inspect"};

		CHECK(folder_icon(root, LEN(args), args) == 0);
	}
	expect("foldericon-core\tinspect\tfolder\n");
	clear_trace();
	{
		char *args[] = {"inspect", "type:com.apple.trash-full"};

		CHECK(folder_icon(root, LEN(args), args) == 0);
	}
	expect("foldericon-core\tinspect\ttype:com.apple.trash-full\n");

	clear_trace();
	{
		char *args[] = {"render", output};

		CHECK(folder_icon(root, LEN(args), args) == 0);
	}
	line = pathf("foldericon-core\trender\t%s\n", output);
	expect(line);
	free(line);
	clear_trace();
	{
		char *args[] = {"render", output, "512",
		                "type:com.apple.trash-full"};

		CHECK(folder_icon(root, LEN(args), args) == 0);
	}
	line = pathf("foldericon-core\trender\t%s\t512\t"
	             "type:com.apple.trash-full\n",
	             output);
	expect(line);
	free(line);

	clear_trace();
	{
		char *args[] = {"refresh"};

		CHECK(folder_icon(root, LEN(args), args) == 0);
	}
	expect("killall\t-u\t");
	expect("\tDock\tFinder\n");

	remove_tree(tmp);
	free(app);
	free(image);
	free(profile);
	free(output);
	free(trace);
	puts("PASS: app and folder icon dispatch, backups and elevation");
	return 0;
}
