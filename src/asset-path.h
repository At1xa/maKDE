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

static inline int
mkd_kde_find(const char *rel, int is_dir, char *out, size_t size)
{
	char dir[1024], cand[1024];
	size_t idx;
	int rc, n;

	if (!rel || !*rel || !out || !size)
		return 0;
	for (idx = 0; (rc = mkd_kde_search_dir(idx, dir, sizeof(dir))) >= 0;
	     idx++) {
		if (!rc)
			continue;
		n = snprintf(cand, sizeof(cand), "%s/%s", dir, rel);
		if (n > 0 && (size_t)n < sizeof(cand) &&
		    (is_dir ? mkd_asset_dir_exists(cand) :
		              mkd_asset_file_exists(cand))) {
			n = snprintf(out, size, "%s", cand);
			return n > 0 && (size_t)n < size;
		}
	}
	return 0;
}

static inline int
mkd_kde_ini_value(const char *path, const char *section, const char *key,
                   char *out, size_t size)
{
	char line[512], group[128] = "", *eq, *ke, *end;
	FILE *file;
	size_t klen;
	int n;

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
		for (ke = eq; ke > line && (ke[-1] == ' ' || ke[-1] == '\t');)
			ke--;
		if ((size_t)(ke - line) != klen || strncmp(line, key, klen))
			continue;
		for (eq++; *eq == ' ' || *eq == '\t';)
			eq++;
		if (*eq) {
			n = snprintf(out, size, "%s", eq);
			fclose(file);
			return n > 0 && (size_t)n < size;
		}
	}
	fclose(file);
	return 0;
}

static inline int
mkd_kde_lnf_default(const char *data_dir, const char *lnf,
                     const char *section, const char *key, char *out,
                     size_t size)
{
	char path[1024];

	if (!data_dir || !*data_dir || !lnf || !*lnf ||
	    snprintf(path, sizeof(path),
	             "%s/plasma/look-and-feel/%s/contents/defaults", data_dir,
	             lnf) >= (int)sizeof(path))
		return 0;
	return mkd_kde_ini_value(path, section, key, out, size);
}

static inline int
mkd_kde_lnf_lookup(const char *lnf, const char *section, const char *key,
                    char *out, size_t size)
{
	char dir[1024], path[1024];
	const char *root;
	size_t idx;
	int rc;

	if (!lnf || !*lnf)
		return 0;
	for (idx = 0; (rc = mkd_kde_search_dir(idx, dir, sizeof(dir))) >= 0;
	     idx++)
		if (rc &&
		    mkd_kde_lnf_default(dir, lnf, section, key, out, size))
			return 1;
	return (root = getenv("MKD_ROOT")) && *root &&
	       snprintf(path, sizeof(path),
	                "%s/vendor/oxygen/lookandfeel/%s/contents/defaults",
	                root, lnf) < (int)sizeof(path) &&
	       mkd_kde_ini_value(path, section, key, out, size);
}

static inline const char *
mkd_json_skip_ws(const char *p)
{
	while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')
		p++;
	return p;
}

static inline const char *
mkd_json_skip_str(const char *p)
{
	if (*p != '"')
		return NULL;
	for (p++; *p && *p != '"'; p++)
		if (*p == '\\' && p[1])
			p++;
	return *p == '"' ? p + 1 : NULL;
}

static inline const char *
mkd_json_skip_val(const char *p, int depth)
{
	char open, close;

	if (depth > 32)
		return NULL;
	p = mkd_json_skip_ws(p);
	if (*p == '"')
		return mkd_json_skip_str(p);
	if (*p == '{' || *p == '[') {
		open = *p++;
		close = open == '{' ? '}' : ']';
		p = mkd_json_skip_ws(p);
		if (*p == close)
			return p + 1;
		for (;;) {
			if (open == '{') {
				if (!(p = mkd_json_skip_str(p)))
					return NULL;
				p = mkd_json_skip_ws(p);
				if (*p++ != ':')
					return NULL;
			}
			if (!(p = mkd_json_skip_val(p, depth + 1)))
				return NULL;
			p = mkd_json_skip_ws(p);
			if (*p == close)
				return p + 1;
			if (*p++ != ',')
				return NULL;
			p = mkd_json_skip_ws(p);
		}
	}
	while (*p && *p != ',' && *p != '}' && *p != ']' && *p != ' ' &&
	       *p != '\t' && *p != '\r' && *p != '\n')
		p++;
	return p;
}

/* Extracts a top-level string value (or nested section.key when section !=
 * NULL) from a JSON object file without external dependencies. */
static inline int
mkd_json_file_field(const char *path, const char *section, const char *key,
                    char *out, size_t size, int is_bool)
{
	FILE *f;
	char *buf;
	long len;
	const char *p, *ks, *ke, *vs, *ve;
	size_t klen, slen, n;
	int in_sec = section == NULL;

	if (!path || !*path || !key || !*key || (out && !size))
		return 0;
	if (!(f = fopen(path, "rb")))
		return 0;
	if (fseek(f, 0, SEEK_END) != 0 || (len = ftell(f)) <= 0 ||
	    len > 1048576 || fseek(f, 0, SEEK_SET) != 0) {
		fclose(f);
		return 0;
	}
	if (!(buf = malloc((size_t)len + 1))) {
		fclose(f);
		return 0;
	}
	n = fread(buf, 1, (size_t)len, f);
	fclose(f);
	buf[n] = '\0';
	klen = strlen(key);
	slen = section ? strlen(section) : 0;
	p = mkd_json_skip_ws(buf);
	if (*p != '{') {
		free(buf);
		return 0;
	}
	p = mkd_json_skip_ws(p + 1);
	if (!in_sec) {
		while (*p && *p != '}') {
			if (*p != '"')
				break;
			ks = p + 1;
			if (!(ke = mkd_json_skip_str(p)))
				break;
			p = mkd_json_skip_ws(ke);
			if (*p++ != ':')
				break;
			vs = mkd_json_skip_ws(p);
			if (!(ve = mkd_json_skip_val(vs, 0)))
				break;
			if ((size_t)(ke - 1 - ks) == slen &&
			    !memcmp(ks, section, slen) && *vs == '{') {
				p = mkd_json_skip_ws(vs + 1);
				in_sec = 1;
				break;
			}
			p = mkd_json_skip_ws(ve);
			if (*p == ',')
				p = mkd_json_skip_ws(p + 1);
		}
	}
	if (!in_sec) {
		free(buf);
		return 0;
	}
	while (*p && *p != '}') {
		if (*p != '"')
			break;
		ks = p + 1;
		if (!(ke = mkd_json_skip_str(p)))
			break;
		p = mkd_json_skip_ws(ke);
		if (*p++ != ':')
			break;
		vs = mkd_json_skip_ws(p);
		if (!(ve = mkd_json_skip_val(vs, 0)))
			break;
		if ((size_t)(ke - 1 - ks) == klen && !memcmp(ks, key, klen)) {
			if (is_bool) {
				int on = !strncmp(vs, "true", 4) ||
				         (*vs == '1' &&
				          (vs[1] < '0' || vs[1] > '9'));
				free(buf);
				return on;
			}
			if (*vs == '"' && ve > vs + 2) {
				size_t w = 0;
				const char *q;
				for (q = vs + 1; q < ve - 1 && w + 1 < size;
				     q++) {
					if (*q == '\\' && q + 1 < ve - 1)
						q++;
					out[w++] = *q;
				}
				out[w] = '\0';
				free(buf);
				return w > 0;
			}
			free(buf);
			return 0;
		}
		p = mkd_json_skip_ws(ve);
		if (*p == ',')
			p = mkd_json_skip_ws(p + 1);
	}
	free(buf);
	return 0;
}

static inline int
mkd_config_icons_enabled_path(const char *cfg_dir)
{
	char path[1024];

	if (!cfg_dir || !*cfg_dir ||
	    snprintf(path, sizeof(path), "%s/config.json", cfg_dir) >=
	            (int)sizeof(path))
		return 0;
	return mkd_json_file_field(path, "icons", "enabled", NULL, 0, 1);
}

static inline int
mkd_kde_resolve_setting(const char *env_name, const char *lnf_section,
                        const char *lnf_key, const char *default_value,
                        char *out, size_t size)
{
	static const struct {
		const char *sec, *key, *jkey;
	} map[3] = {
		{ "plasmarc][Theme", "name", "plasmaTheme" },
		{ "kdeglobals][Icons", "Theme", "iconTheme" },
		{ "kdeglobals][General", "ColorScheme", "colorScheme" },
	};
	const char *v;
	char cfg_dir[1024], cfg_file[1024], theme_name[256], theme_file[1024],
		lnf[256];
	size_t i;
	int n;

	if (!out || !size)
		return 0;
	if (env_name && (v = getenv(env_name)) && *v) {
		n = snprintf(out, size, "%s", v);
		return n > 0 && (size_t)n < size;
	}
	if ((v = getenv("MKD_LOOK_AND_FEEL")) && *v &&
	    mkd_kde_lnf_lookup(v, lnf_section, lnf_key, out, size))
		return 1;
	if (mkd_config_dir(cfg_dir, sizeof(cfg_dir)) &&
	    snprintf(cfg_file, sizeof(cfg_file), "%s/config.json", cfg_dir) <
	            (int)sizeof(cfg_file)) {
		if (!mkd_json_file_field(cfg_file, NULL, "theme", theme_name,
		                         sizeof(theme_name), 0))
			snprintf(theme_name, sizeof(theme_name), "oxygen");
		if (snprintf(theme_file, sizeof(theme_file),
		             "%s/themes/%s.json", cfg_dir,
		             theme_name) < (int)sizeof(theme_file)) {
			for (i = 0; lnf_section && lnf_key && i < 3; i++)
				if (!strcmp(lnf_section, map[i].sec) &&
				    !strcmp(lnf_key, map[i].key) &&
				    mkd_json_file_field(theme_file, NULL,
				                        map[i].jkey, out, size,
				                        0))
					return 1;
			if (mkd_json_file_field(theme_file, NULL,
			                        "lookAndFeel", lnf,
			                        sizeof(lnf), 0) &&
			    mkd_kde_lnf_lookup(lnf, lnf_section, lnf_key, out,
			                       size))
				return 1;
		}
	}
	n = snprintf(out, size, "%s", default_value);
	return n > 0 && (size_t)n < size;
}
