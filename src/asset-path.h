/* Requires stdio.h, stdlib.h, string.h and sys/stat.h.
 * Legacy configurations name assets/oxygen-ROLE or assets/oxygen;
 * mkd_asset_path rewrites them into OUT, or returns PATH unchanged. */

static inline const char *
mkd_asset_path(const char *path, char *out, size_t size)
{
	static const char *const roles[5] = { "panel", "dock", "tasks", "tray",
	                                      "buttons" };
	const char *at = strstr(path, "assets/oxygen"), *rest;
	size_t i, n;

	if (!at)
		return path;
	rest = at + 13;
	for (i = 0; i < 5; i++) {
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
mkd_asset_dir_exists(const char *path)
{
	struct stat st;

	return path && *path && stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static inline int
mkd_asset_file_exists(const char *path)
{
	struct stat st;

	return path && *path && stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

static inline int
mkd_xdg_dir(const char *env, const char *xdg_env, const char *home_sfx,
             char *out, size_t size)
{
	const char *envs[3], *sfxs[3], *v;
	size_t i;
	int n;

	if (!out || !size)
		return 0;
	envs[0] = env;
	envs[1] = xdg_env;
	envs[2] = "HOME";
	sfxs[0] = "";
	sfxs[1] = "/makde";
	sfxs[2] = home_sfx;
	for (i = 0; i < 3; i++) {
		if (envs[i] && (v = getenv(envs[i])) && *v) {
			n = snprintf(out, size, "%s%s", v, sfxs[i]);
			return n > 0 && (size_t)n < size;
		}
	}
	return 0;
}

static inline int
mkd_kde_data_dir(char *out, size_t size)
{
	return mkd_xdg_dir("MKD_DATA_DIR", "XDG_DATA_HOME",
	                    "/.local/share/makde", out, size);
}

static inline int
mkd_config_dir(char *out, size_t size)
{
	return mkd_xdg_dir("MKD_CONFIG_DIR", "XDG_CONFIG_HOME",
	                    "/.config/makde", out, size);
}

static inline int
mkd_asset_dir(const char *root, const char *role, char *out, size_t size)
{
	char base[1024], cand[1024];
	int has_data, n;

	if (!role || !*role || !out || !size)
		return 0;
	has_data = mkd_kde_data_dir(base, sizeof(base));
	if (has_data) {
		n = snprintf(cand, sizeof(cand), "%s/assets/%s", base, role);
		if (n > 0 && (size_t)n < sizeof(cand) &&
		    mkd_asset_dir_exists(cand)) {
			n = snprintf(out, size, "%s", cand);
			return n > 0 && (size_t)n < size;
		}
	}
	if (root && *root) {
		n = snprintf(cand, sizeof(cand), "%s/build/assets/%s", root,
		             role);
		if (n > 0 && (size_t)n < sizeof(cand) &&
		    mkd_asset_dir_exists(cand)) {
			n = snprintf(out, size, "%s", cand);
			return n > 0 && (size_t)n < size;
		}
		n = snprintf(cand, sizeof(cand), "%s/assets/%s", root, role);
		if (n > 0 && (size_t)n < sizeof(cand) &&
		    mkd_asset_dir_exists(cand)) {
			n = snprintf(out, size, "%s", cand);
			return n > 0 && (size_t)n < size;
		}
	}
	if (has_data) {
		n = snprintf(out, size, "%s/assets/%s", base, role);
		return n > 0 && (size_t)n < size;
	}
	if (root && *root) {
		n = snprintf(out, size, "%s/build/assets/%s", root, role);
		return n > 0 && (size_t)n < size;
	}
	return 0;
}

static inline int
mkd_kde_search_dir(size_t idx, char *out, size_t size)
{
	static const char *const xdg_s[3] = { "/makde/kde", "/makde", "" };
	static const char *const sys_d[2] = { "/opt/homebrew/share",
	                                      "/usr/local/share" };
	const char *v;
	size_t len;
	int n;

	if (!out || !size || idx >= 8)
		return -1;
	out[0] = '\0';
	if (idx < 2) {
		if (!(v = getenv("MKD_DATA_DIR")) || !*v)
			return 0;
		n = snprintf(out, size, "%s%s", v, idx ? "" : "/kde");
	} else if (idx < 5) {
		if ((v = getenv("XDG_DATA_HOME")) && *v)
			n = snprintf(out, size, "%s%s", v, xdg_s[idx - 2]);
		else if ((v = getenv("HOME")) && *v)
			n = snprintf(out, size, "%s/.local/share%s", v,
			             xdg_s[idx - 2]);
		else
			return 0;
	} else if (idx < 7) {
		n = snprintf(out, size, "%s", sys_d[idx - 5]);
	} else {
		if (!(v = getenv("MKD_ROOT")) || !*v)
			return 0;
		len = strlen(v);
		if (len > sizeof("/libexec/makde") - 1 &&
		    !strcmp(v + len - (sizeof("/libexec/makde") - 1),
		            "/libexec/makde"))
			n = snprintf(
				out, size, "%.*s/share/makde",
				(int)(len - (sizeof("/libexec/makde") - 1)),
				v);
		else
			n = snprintf(out, size, "%s/../../share/makde", v);
	}
	return n > 0 && (size_t)n < size;
}
