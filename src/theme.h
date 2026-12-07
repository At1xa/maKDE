/* Requires stddef.h, stdio.h, stdlib.h, string.h, limits.h, asset-path.h,
 * util.h. */
int theme_run(const char *root, const char *verb, int argc, char **argv);

static inline char *
mak4_resolve_icon_table(const char *root, const char *icon_theme,
                        const char *const *search_dirs, size_t nsearch)
{
	const char *env = getenv("THEME"), *base, *name;
	char data_dir[1024], path[PATH_MAX];
	size_t idx;
	int rc;

	if (env && *env)
		return copy_string(env);
	if (icon_theme && *icon_theme) {
		base = strrchr(icon_theme, '/');
		name = (base && base[1]) ? base + 1 : icon_theme;
		if (root && *root &&
		    snprintf(path, sizeof(path), "%s/themes/%s.tsv", root,
		             name) < (int)sizeof(path) &&
		    mak4_asset_file_exists(path))
			return copy_string(path);
		if (search_dirs) {
			for (idx = 0; idx < nsearch; idx++) {
				if (search_dirs[idx] &&
				    snprintf(path, sizeof(path),
				             "%s/themes/%s.tsv",
				             search_dirs[idx],
				             name) < (int)sizeof(path) &&
				    mak4_asset_file_exists(path))
					return copy_string(path);
			}
		} else {
			for (idx = 0;
			     (rc = mak4_kde_search_dir(idx, data_dir,
			                               sizeof(data_dir))) >= 0;
			     idx++) {
				if (!rc)
					continue;
				if (snprintf(path, sizeof(path),
				             "%s/themes/%s.tsv", data_dir,
				             name) < (int)sizeof(path) &&
				    mak4_asset_file_exists(path))
					return copy_string(path);
			}
		}
	}
	if (root && *root)
		return pathf("%s/themes/icons.tsv", root);
	return NULL;
}
