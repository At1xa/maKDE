#ifndef MAK4_ASSET_PATH_H
#define MAK4_ASSET_PATH_H

/* Requires stdio.h, stdlib.h, and string.h.
 * Generated artwork lives in role directories (assets/panel, assets/tasks,
 * assets/tray, assets/buttons, assets/icons). Configurations written before
 * the theme became a build variable name assets/oxygen-ROLE or assets/oxygen;
 * mak4_asset_path writes the role path for those into OUT and returns OUT,
 * or returns PATH unchanged. */
static inline const char *
mak4_asset_path(const char *path, char *out, size_t size)
{
	static const char *const roles[] = {"panel", "tasks", "tray", "buttons"};
	const char *at = strstr(path, "assets/oxygen"), *rest;
	size_t i, n;

	if (!at)
		return path;
	rest = at + sizeof("assets/oxygen") - 1;
	for (i = 0; i < sizeof(roles) / sizeof(*roles); ++i) {
		n = strlen(roles[i]);
		if (rest[0] == '-' && !strncmp(rest + 1, roles[i], n) &&
		    (rest[n + 1] == '/' || !rest[n + 1])) {
			snprintf(out, size, "%.*sassets/%s%s", (int)(at - path),
			    path, roles[i], rest + n + 1);
			return out;
		}
	}
	if (rest[0] == '/' || !rest[0]) {
		snprintf(out, size, "%.*sassets/icons%s", (int)(at - path), path,
		    rest);
		return out;
	}
	return path;
}

/* Resolves the KDE theme data directory:
 *   $MAK4_DATA_DIR, else ${XDG_DATA_HOME}/mak4, else ${HOME}/.local/share/mak4.
 * Returns 1 on success, 0 if unavailable or truncated. */
static inline int
mak4_kde_data_dir(char *out, size_t size)
{
	const char *env;
	int n;

	if (!out || !size)
		return 0;
	env = getenv("MAK4_DATA_DIR");
	if (env && *env) {
		n = snprintf(out, size, "%s", env);
		return n > 0 && (size_t)n < size;
	}
	env = getenv("XDG_DATA_HOME");
	if (env && *env) {
		n = snprintf(out, size, "%s/mak4", env);
		return n > 0 && (size_t)n < size;
	}
	env = getenv("HOME");
	if (env && *env) {
		n = snprintf(out, size, "%s/.local/share/mak4", env);
		return n > 0 && (size_t)n < size;
	}
	return 0;
}

/* Reads a key from <data_dir>/plasma/look-and-feel/<lnf>/contents/defaults.
 * Section headers in KDE LNF defaults have the form [file][Group] or [Group].
 * Returns 1 if found and copied into OUT, 0 otherwise. */
static inline int
mak4_kde_lnf_default(const char *data_dir, const char *lnf,
    const char *section, const char *key, char *out, size_t size)
{
	char path[1024], line[512], group[128] = "";
	FILE *file;
	size_t klen;
	char *eq, *end;

	if (!data_dir || !*data_dir || !lnf || !*lnf || !section || !key ||
	    !out || !size)
		return 0;
	if (snprintf(path, sizeof(path),
	    "%s/plasma/look-and-feel/%s/contents/defaults", data_dir, lnf) >=
	    (int)sizeof(path))
		return 0;
	file = fopen(path, "r");
	if (!file)
		return 0;
	klen = strlen(key);
	while (fgets(line, sizeof(line), file)) {
		line[strcspn(line, "\r\n")] = '\0';
		if (line[0] == '[') {
			end = strrchr(line, ']');
			if (end && end > line) {
				*end = '\0';
				snprintf(group, sizeof(group), "%s", line + 1);
			}
			continue;
		}
		if (strcmp(group, section))
			continue;
		eq = strchr(line, '=');
		if (!eq || (size_t)(eq - line) != klen ||
		    strncmp(line, key, klen))
			continue;
		++eq;
		while (*eq == ' ' || *eq == '\t')
			++eq;
		if (*eq) {
			int n = snprintf(out, size, "%s", eq);
			fclose(file);
			return n > 0 && (size_t)n < size;
		}
	}
	fclose(file);
	return 0;
}

/* Resolves the active theme setting from ENV_NAME, then Look-and-Feel defaults,
 * then DEFAULT_VALUE ("oxygen" / "Oxygen"). */
static inline int
mak4_kde_resolve_setting(const char *env_name, const char *lnf_section,
    const char *lnf_key, const char *default_value, char *out, size_t size)
{
	const char *env, *lnf;
	char data_dir[1024];
	int n;

	if (!out || !size)
		return 0;
	if (env_name && (env = getenv(env_name)) && *env) {
		n = snprintf(out, size, "%s", env);
		return n > 0 && (size_t)n < size;
	}
	lnf = getenv("MAK4_LOOK_AND_FEEL");
	if (lnf && *lnf && mak4_kde_data_dir(data_dir, sizeof(data_dir)) &&
	    mak4_kde_lnf_default(data_dir, lnf, lnf_section, lnf_key, out, size))
		return 1;
	n = snprintf(out, size, "%s", default_value);
	return n > 0 && (size_t)n < size;
}

#endif
