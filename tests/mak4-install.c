#include "helpers.h"
#define main install_main_orig
#include "../src/install.c"
#undef main

struct test_args {
	int argc;
	char **argv;
};

static int
call_install(void *arg)
{
	struct test_args *ta = arg;

	return install_main(ta->argc, ta->argv);
}

static void
sync_replacement(const char *tool)
{
	char directory[PATH_MAX], old[4] = {0};
	char *source, *target, *destination;
	struct stat before, after;
	struct timespec times[2] = {{12345678, 0}, {12345678, 0}};
	int held;

	test_mkdtemp(directory, sizeof(directory), "mak4-sync");
	source = pathf("%s/source", directory);
	destination = pathf("%s/target", directory);
	target = pathf("%s/target/source", directory);
	test_write_text(source, "new");
	test_write_text(target, "old");
	CHECK(chmod(source, 0751) == 0);
	CHECK(utimensat(AT_FDCWD, source, times, 0) == 0);
	CHECK(stat(target, &before) == 0);
	held = open(target, O_RDONLY);
	CHECK(held >= 0);
	CHECK(run((char *[]){(char *)tool, "into",
	    destination, source, NULL}, NULL, -1) == 0);
	CHECK(read(held, old, 3) == 3 && !strcmp(old, "old"));
	CHECK(close(held) == 0 && stat(target, &after) == 0);
	CHECK(before.st_ino != after.st_ino);
	CHECK((after.st_mode & 07777) == 0751 && after.st_mtime == 12345678);
	held = open(target, O_RDONLY);
	CHECK(held >= 0);
	CHECK(read(held, old, 3) == 3 && !strcmp(old, "new"));
	CHECK(close(held) == 0);
	free(source);
	free(target);
	free(destination);
	remove_tree(directory);
}

int
main(int argc, char **argv)
{
	char root_tmp[PATH_MAX], dest_tmp[PATH_MAX], data_tmp[PATH_MAX];
	char link_target[PATH_MAX], buf[8192] = { 0 };
	char *path, *tree_sub;
	const char *bad_prefixes[] = { "", "relative/prefix", "/",
	                               "/has/\n/newline" };
	static const struct {
		const char *rel, *body;
	} seed_tree[] = {
		{ "src/root.c", "int main(void) { return 0; }\n" },
		{ "config/panel.json", "{}\n" },
		{ "themes/oxygen.tsv", "theme\n" },
		{ "profiles/default", "profile\n" },
		{ "assets/logo.png", "logo\n" },
		{ "assets/sources/src.svg", "svg\n" },
		{ "assets/build-icons.sh", "build-oxygen\n" },
		{ "assets/build-tray.sh", "build-tray\n" },
		{ "assets/.DS_Store", "ds_store\n" },
		{ "man/man7/mak4-dock.7", ".TH MAK4-DOCK 7\n" },
		{ "man/man1/mak4.1", ".TH MAK4 1\n" },
	};
	static const struct {
		const char *rel, *body;
	} seed_bins[] = {
		{ "build/.production-manifest",
		  "build/mak4\nbuild/mak4-root\nbuild/mak4-runtime\n"
		  "build/mak4-status-owners\nbuild/core-a\nbuild/core-b\n"
		  "build/panel-export\nbuild/tasks-export\nbuild/"
		  "buttons-export\n"
		  "build/aurorae-export\nbuild/icon-export\n"
		  "build/icon-lookup\nbuild/svg-filter\n" },
		{ "build/mak4-root", "binary-root\n" },
		{ "build/mak4-runtime", "binary-runtime\n" },
		{ "build/mak4-status-owners", "binary-status-owners\n" },
		{ "build/mak4", "binary-mak4\n" },
		{ "build/core-a", "binary-core-a\n" },
		{ "build/core-b", "binary-core-b\n" },
		{ "build/panel-export", "binary-panel-export\n" },
		{ "build/tasks-export", "binary-tasks-export\n" },
		{ "build/buttons-export", "binary-buttons-export\n" },
		{ "build/aurorae-export", "binary-aurorae-export\n" },
		{ "build/icon-export", "binary-icon-export\n" },
		{ "build/icon-lookup", "binary-icon-lookup\n" },
		{ "build/svg-filter", "binary-svg-filter\n" },
		{ "build/stale-tool", "binary-stale\n" },
	};
	static const char *const synced_files[] = {
		"opt/mak4/libexec/mak4/build/mak4-root",
		"opt/mak4/libexec/mak4/build/mak4-runtime",
		"opt/mak4/libexec/mak4/build/mak4-status-owners",
		"opt/mak4/libexec/mak4/config/panel.json",
		"opt/mak4/libexec/mak4/themes/oxygen.tsv",
		"opt/mak4/libexec/mak4/profiles/default",
		"opt/mak4/libexec/mak4/assets/logo.png",
		"opt/mak4/libexec/mak4/build/mak4",
		"opt/mak4/libexec/mak4/build/core-a",
		"opt/mak4/libexec/mak4/build/core-b",
		"opt/mak4/libexec/mak4/build/panel-export",
		"opt/mak4/libexec/mak4/build/tasks-export",
		"opt/mak4/libexec/mak4/build/buttons-export",
		"opt/mak4/libexec/mak4/build/aurorae-export",
		"opt/mak4/libexec/mak4/build/icon-export",
		"opt/mak4/libexec/mak4/build/icon-lookup",
		"opt/mak4/libexec/mak4/build/svg-filter",
		"opt/mak4/libexec/mak4/mak4",
		"opt/mak4/share/man/man7/mak4-dock.7",
		"opt/mak4/libexec/mak4/.source-root",
		"opt/mak4/libexec/mak4/.installed",
		"opt/mak4/libexec/mak4/.build-receipt",
		"opt/mak4/share/man/man1/mak4.1",
	};
	static const char *const pruned_files[] = {
		"opt/mak4/libexec/mak4/assets/sources",
		"opt/mak4/libexec/mak4/assets/build-icons.sh",
		"opt/mak4/libexec/mak4/assets/build-tray.sh",
		"opt/mak4/libexec/mak4/assets/.DS_Store",
		"opt/mak4/libexec/mak4/build/stale-tool",
	};
	static const struct {
		const char *rel, *body;
	} vendor_src[] = {
		{ "vendor/oxygen/desktoptheme/oxygen/colors",
		  "oxygen-colors\n" },
		{ "vendor/oxygen/color-schemes/Oxygen.colors",
		  "scheme-oxygen\n" },
		{ "vendor/oxygen/lookandfeel/org.kde.oxygen/contents/defaults",
		  "[plasmarc][Theme]\nname=oxygen\n" },
		{ "vendor/oxygen-icons/index.theme",
		  "[Icon Theme]\nName=Oxygen\n" },
		{ "vendor/libplasma/src/desktoptheme/breeze/plasmarc",
		  "[BlurBehindEffect]\nenabled=true\n" },
	};
	static const char *const xdg_present[] = {
		"color-schemes/Oxygen.colors",
		"icons/oxygen/index.theme",
		"plasma/look-and-feel/org.kde.oxygen/contents/defaults",
		"plasma/desktoptheme/breeze/plasmarc",
		"plasma/desktoptheme/breeze-dark/colors",
	};
	struct test_args ta;
	size_t i;

	if (argc < 3) {
		fprintf(stderr, "usage: %s SYNC HASH\n", argv[0]);
		return 1;
	}
	CHECK(access(argv[1], X_OK) == 0 && access(argv[2], X_OK) == 0);
	sync_replacement(argv[1]);
	CHECK(setenv("MAK4_SYNC", argv[1], 1) == 0);
	CHECK(setenv("MAK4_HASH", argv[2], 1) == 0);
	test_mkdtemp(root_tmp, sizeof(root_tmp), "mak4-inst-root");
	test_mkdtemp(dest_tmp, sizeof(dest_tmp), "mak4-inst-dest");
	CHECK(setenv("MAK4_ROOT", root_tmp, 1) == 0);
	unsetenv("MAK4_VENDOR_DIR");

	/* Prefix validation errors */
	ta.argc = 2;
	for (i = 0; i < LEN(bad_prefixes); i++) {
		ta.argv =
			(char *[]){ "install", (char *)bad_prefixes[i], NULL };
		CHECK(test_run_fn(call_install, &ta, 1) != 0);
	}

	/* Destination matches root error: root is <base>/libexec/mak4 */
	tree_sub = pathf("%s/libexec/mak4", root_tmp);
	mkdir_p(tree_sub);
	CHECK(setenv("MAK4_ROOT", tree_sub, 1) == 0);
	ta.argc = 3;
	ta.argv = (char *[]){ "install", root_tmp, "", NULL };
	CHECK(test_run_fn(call_install, &ta, 1) != 0);
	free(tree_sub);
	CHECK(setenv("MAK4_ROOT", root_tmp, 1) == 0);

	for (i = 0; i < LEN(seed_tree); i++)
		test_write_textf(root_tmp, seed_tree[i].rel,
		                 seed_tree[i].body);

	/* Missing manifest error: trees exist but no .production-manifest */
	ta.argc = 3;
	ta.argv = (char *[]){ "install", "/usr/local", dest_tmp, NULL };
	CHECK(test_run_fn(call_install, &ta, 1) != 0);

	for (i = 0; i < LEN(seed_bins); i++)
		test_write_textf(root_tmp, seed_bins[i].rel,
		                 seed_bins[i].body);

	/* Successful install into custom destdir */
	ta.argc = 3;
	ta.argv = (char *[]){ "install", "/opt/mak4", dest_tmp, NULL };
	CHECK(test_run_fn(call_install, &ta, 1) == 0);

	for (i = 0; i < LEN(synced_files); i++)
		CHECK(test_is_filef(dest_tmp, synced_files[i]));
	for (i = 0; i < LEN(pruned_files); i++)
		CHECK(test_absentf(dest_tmp, pruned_files[i]));

	{
		static const char *const receipt_entries[] = {
			"build/mak4-runtime",   "build/mak4-status-owners",
			"build/panel-export",   "build/tasks-export",
			"build/buttons-export", "build/aurorae-export",
			"build/icon-export",    "build/icon-lookup",
			"build/svg-filter",
		};
		path = pathf("%s/opt/mak4/libexec/mak4/.build-receipt",
		             dest_tmp);
		test_read_buf(path, buf, sizeof(buf));
		free(path);
		for (i = 0; i < LEN(receipt_entries); i++)
			CHECK(strstr(buf, receipt_entries[i]) != NULL);
	}

	path = pathf("%s/opt/mak4/bin/mak4", dest_tmp);
	test_readlink_str(path, link_target, sizeof(link_target));
	CHECK(!strcmp(link_target, "../libexec/mak4/mak4"));
	free(path);

	/* Test update and pruning of unexpected binary */
	test_write_textf(dest_tmp, "opt/mak4/libexec/mak4/build/obsolete-tool",
	                 "obsolete\n");
	CHECK(test_is_filef(dest_tmp,
	                    "opt/mak4/libexec/mak4/build/obsolete-tool"));
	CHECK(test_run_fn(call_install, &ta, 1) == 0);
	CHECK(test_absentf(dest_tmp,
	                   "opt/mak4/libexec/mak4/build/obsolete-tool"));

	/* Test without destdir sets .install-prefix in root/build */
	ta.argc = 2;
	ta.argv = (char *[]){ "install", dest_tmp, NULL };
	CHECK(test_run_fn(call_install, &ta, 1) == 0);
	path = pathf("%s/build/.install-prefix", root_tmp);
	CHECK(test_is_file(path));
	test_read_buf(path, buf, sizeof(buf));
	CHECK(strstr(buf, dest_tmp) != NULL);
	free(path);

	/* Test vendor/ -> XDG/MAK4_DATA_DIR non-destructive KDE theme install
	 * + DESTDIR isolation */
	test_mkdtemp(data_tmp, sizeof(data_tmp), "mak4-inst-data");
	for (i = 0; i < LEN(vendor_src); i++)
		test_write_textf(root_tmp, vendor_src[i].rel,
		                 vendor_src[i].body);
	test_write_textf(data_tmp, "plasma/desktoptheme/breeze-dark/colors",
	                 "user-breeze-dark\n");
	test_write_textf(data_tmp, "plasma/desktoptheme/oxygen/colors",
	    "user-customized-oxygen\n");

	unsetenv("MAK4_DATA_DIR");
	ta.argc = 3;
	ta.argv = (char *[]){"install", "/opt/mak4", dest_tmp, NULL};
	CHECK(test_run_fn(call_install, &ta, 1) == 0);
	CHECK(test_is_filef(dest_tmp,
	    "opt/mak4/share/mak4/plasma/desktoptheme/oxygen/colors"));
	CHECK(test_absentf(data_tmp, "color-schemes/Oxygen.colors"));

	CHECK(setenv("MAK4_DATA_DIR", data_tmp, 1) == 0);
	ta.argc = 2;
	ta.argv = (char *[]){"install", dest_tmp, NULL};
	CHECK(test_run_fn(call_install, &ta, 1) == 0);
	for (i = 0; i < LEN(xdg_present); i++)
		CHECK(test_is_filef(data_tmp, xdg_present[i]));
	path = pathf("%s/plasma/desktoptheme/oxygen/colors", data_tmp);
	test_read_buf(path, buf, sizeof(buf));
	CHECK(strcmp(buf, "user-customized-oxygen\n") == 0);
	free(path);
	unsetenv("MAK4_DATA_DIR");

	remove_tree(data_tmp);
	remove_tree(root_tmp);
	remove_tree(dest_tmp);
	puts("PASS: mak4 install tree synchronization, manifest pruning and receipts");
	return 0;
}
