/* Requires stdio.h, stdlib.h, and string.h.
 * Legacy configurations name assets/oxygen-ROLE or assets/oxygen;
 * mak4_asset_path rewrites them into OUT, or returns PATH unchanged. */
static inline const char *
mak4_asset_path(const char *path, char *out, size_t size)
{
	static const char *const roles[] = { "panel", "dock", "tasks", "tray",
	                                     "buttons" };
	const char *at = strstr(path, "assets/oxygen"), *rest;
	size_t i, n;

	if (!at)
		return path;
	rest = at + sizeof("assets/oxygen") - 1;
	for (i = 0; i < sizeof(roles) / sizeof(*roles); ++i) {
		n = strlen(roles[i]);
		if (rest[0] == '-' && !strncmp(rest + 1, roles[i], n) &&
		    (rest[n + 1] == '/' || !rest[n + 1])) {
			snprintf(out, size, "%.*sassets/%s%s",
			         (int)(at - path), path, roles[i],
			         rest + n + 1);
			return out;
		}
	}
	if (rest[0] == '/' || !rest[0]) {
		snprintf(out, size, "%.*sassets/icons%s", (int)(at - path),
		         path, rest);
		return out;
	}
	return path;
}

static inline int
mak4_asset_dir_exists(const char *path)
{
	char probe[1024];
	FILE *f;
	int n;

	if (!path || !*path)
		return 0;
	n = snprintf(probe, sizeof(probe), "%s/.", path);
	if (n <= 0 || (size_t)n >= sizeof(probe))
		return 0;
	f = fopen(probe, "r");
	if (!f)
		return 0;
	fclose(f);
	return 1;
}

static inline int
mak4_asset_file_exists(const char *path)
{
	FILE *f;

	if (!path || !*path)
		return 0;
	f = fopen(path, "r");
	if (!f)
		return 0;
	fclose(f);
	return 1;
}

static inline int
mak4_kde_data_dir(char *out, size_t size)
{
	const char *env;
	int n;

	if (!out || !size)
		return 0;
	if ((env = getenv("MAK4_DATA_DIR")) && *env)
		n = snprintf(out, size, "%s", env);
	else if ((env = getenv("XDG_DATA_HOME")) && *env)
		n = snprintf(out, size, "%s/mak4", env);
	else if ((env = getenv("HOME")) && *env)
		n = snprintf(out, size, "%s/.local/share/mak4", env);
	else
		return 0;
	return n > 0 && (size_t)n < size;
}

static inline int
mak4_backups_dir(const char *root, char *out, size_t size)
{
	char data_dir[1024];
	int n;

	if (!out || !size)
		return 0;
	if (mak4_kde_data_dir(data_dir, sizeof(data_dir))) {
		n = snprintf(out, size, "%s/backups", data_dir);
		return n > 0 && (size_t)n < size;
	}
	if (!root || !*root)
		return 0;
	n = snprintf(out, size, "%s/backups", root);
	return n > 0 && (size_t)n < size;
}

static inline int
mak4_asset_dir(const char *root, const char *role, char *out, size_t size)
{
	char data_dir[1024], cand[1024];
	int n;

	if (!role || !*role || !out || !size)
		return 0;
	if (mak4_kde_data_dir(data_dir, sizeof(data_dir))) {
		n = snprintf(cand, sizeof(cand), "%s/assets/%s", data_dir,
		             role);
		if (n > 0 && (size_t)n < sizeof(cand) &&
		    mak4_asset_dir_exists(cand)) {
			n = snprintf(out, size, "%s", cand);
			return n > 0 && (size_t)n < size;
		}
	}
	if (!root || !*root)
		return 0;
	n = snprintf(out, size, "%s/assets/%s", root, role);
	return n > 0 && (size_t)n < size;
}

static inline int
mak4_kde_search_dir(size_t idx, char *out, size_t size)
{
	const char *env, *xdg, *home;
	int n;

	if (!out || !size || idx >= 8)
		return -1;
	out[0] = '\0';
	if (idx == 0 || idx == 1) {
		env = getenv("MAK4_DATA_DIR");
		if (!env || !*env)
			return 0;
		n = snprintf(out, size, idx == 0 ? "%s/kde" : "%s", env);
		return n > 0 && (size_t)n < size;
	}
	if (idx >= 2 && idx <= 4) {
		xdg = getenv("XDG_DATA_HOME");
		home = getenv("HOME");
		if (xdg && *xdg) {
			n = snprintf(out, size,
			             idx == 2 ? "%s/mak4/kde" :
			             idx == 3 ? "%s/mak4" :
			                        "%s",
			             xdg);
		} else if (home && *home) {
			n = snprintf(out, size,
			             idx == 2 ? "%s/.local/share/mak4/kde" :
			             idx == 3 ? "%s/.local/share/mak4" :
			                        "%s/.local/share",
			             home);
		} else {
			return 0;
		}
		return n > 0 && (size_t)n < size;
	}
	if (idx == 5 || idx == 6) {
		n = snprintf(out, size, "%s",
		             idx == 5 ? "/opt/homebrew/share" :
		                        "/usr/local/share");
		return n > 0 && (size_t)n < size;
	}
	env = getenv("MAK4_ROOT");
	if (!env || !*env)
		return 0;
	{
		size_t len = strlen(env);
		const char sfx[] = "/libexec/mak4";
		size_t slen = sizeof(sfx) - 1;

		if (len > slen && !strcmp(env + len - slen, sfx))
			n = snprintf(out, size, "%.*s/share/mak4",
			             (int)(len - slen), env);
		else
			n = snprintf(out, size, "%s/../../share/mak4", env);
	}
	return n > 0 && (size_t)n < size;
}

static inline int
mak4_kde_find(const char *rel, int is_dir, char *out, size_t size)
{
	char dir[1024], cand[1024];
	size_t idx;
	int rc, n;

	if (!rel || !*rel || !out || !size)
		return 0;
	for (idx = 0; (rc = mak4_kde_search_dir(idx, dir, sizeof(dir))) >= 0;
	     idx++) {
		if (!rc)
			continue;
		n = snprintf(cand, sizeof(cand), "%s/%s", dir, rel);
		if (n <= 0 || (size_t)n >= sizeof(cand))
			continue;
		if (is_dir ? mak4_asset_dir_exists(cand) :
		             mak4_asset_file_exists(cand)) {
			n = snprintf(out, size, "%s", cand);
			return n > 0 && (size_t)n < size;
		}
	}
	return 0;
}

static inline int
mak4_kde_ini_value(const char *path, const char *section, const char *key,
                   char *out, size_t size)
{
	char line[512], group[128] = "", *eq, *ke, *end;
	FILE *file;
	size_t klen;

	if (!path || !*path || !section || !key || !out || !size ||
	    !(file = fopen(path, "r")))
		return 0;
	klen = strlen(key);
	while (fgets(line, sizeof(line), file)) {
		line[strcspn(line, "\r\n")] = '\0';
		if (line[0] == '[') {
			if ((end = strrchr(line, ']')) && end > line) {
				*end = '\0';
				snprintf(group, sizeof(group), "%s", line + 1);
			}
			continue;
		}
		if (strcmp(group, section) || !(eq = strchr(line, '=')))
			continue;
		for (ke = eq; ke > line && (ke[-1] == ' ' || ke[-1] == '\t');
		     ke--)
			;
		if ((size_t)(ke - line) != klen || strncmp(line, key, klen))
			continue;
		for (eq++; *eq == ' ' || *eq == '\t'; eq++)
			;
		if (*eq) {
			int n = snprintf(out, size, "%s", eq);
			fclose(file);
			return n > 0 && (size_t)n < size;
		}
	}
	fclose(file);
	return 0;
}

static inline int
mak4_kde_lnf_default(const char *data_dir, const char *lnf,
                     const char *section, const char *key, char *out,
                     size_t size)
{
	char path[1024];

	if (!data_dir || !*data_dir || !lnf || !*lnf ||
	    snprintf(path, sizeof(path),
	             "%s/plasma/look-and-feel/%s/contents/defaults", data_dir,
	             lnf) >= (int)sizeof(path))
		return 0;
	return mak4_kde_ini_value(path, section, key, out, size);
}

static inline int
mak4_kde_lnf_lookup(const char *lnf, const char *section, const char *key,
                    char *out, size_t size)
{
	char dir[1024], path[1024];
	const char *root;
	size_t idx;
	int rc;

	if (!lnf || !*lnf)
		return 0;
	for (idx = 0; (rc = mak4_kde_search_dir(idx, dir, sizeof(dir))) >= 0;
	     idx++) {
		if (rc &&
		    mak4_kde_lnf_default(dir, lnf, section, key, out, size))
			return 1;
	}
	if ((root = getenv("MAK4_ROOT")) && *root &&
	    snprintf(path, sizeof(path),
	             "%s/vendor/oxygen/lookandfeel/%s/contents/defaults", root,
	             lnf) < (int)sizeof(path) &&
	    mak4_kde_ini_value(path, section, key, out, size))
		return 1;
	return 0;
}

static inline int
mak4_kde_resolve_setting(const char *env_name, const char *lnf_section,
                         const char *lnf_key, const char *default_value,
                         char *out, size_t size)
{
	const char *env, *lnf, *state_key = NULL;
	char data_dir[1024], state_path[1024], state_lnf[256];
	int n;

	if (!out || !size)
		return 0;
	if (env_name && (env = getenv(env_name)) && *env) {
		n = snprintf(out, size, "%s", env);
		return n > 0 && (size_t)n < size;
	}
	lnf = getenv("MAK4_LOOK_AND_FEEL");
	if (lnf && *lnf &&
	    mak4_kde_lnf_lookup(lnf, lnf_section, lnf_key, out, size))
		return 1;
	if (mak4_kde_data_dir(data_dir, sizeof(data_dir)) &&
	    snprintf(state_path, sizeof(state_path), "%s/theme", data_dir) <
	            (int)sizeof(state_path)) {
		if (lnf_section && lnf_key) {
			if (!strcmp(lnf_section, "plasmarc][Theme") &&
			    !strcmp(lnf_key, "name"))
				state_key = "plasma_theme";
			else if (!strcmp(lnf_section, "kdeglobals][Icons") &&
			         !strcmp(lnf_key, "Theme"))
				state_key = "icon_theme";
			else if (!strcmp(lnf_section, "kdeglobals][General") &&
			         !strcmp(lnf_key, "ColorScheme"))
				state_key = "color_scheme";
		}
		if (state_key && mak4_kde_ini_value(state_path, "Theme",
		                                    state_key, out, size))
			return 1;
		if (mak4_kde_ini_value(state_path, "Theme", "look_and_feel",
		                       state_lnf, sizeof(state_lnf)) &&
		    mak4_kde_lnf_lookup(state_lnf, lnf_section, lnf_key, out,
		                        size))
			return 1;
	}
	n = snprintf(out, size, "%s", default_value);
	return n > 0 && (size_t)n < size;
}
