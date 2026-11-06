#ifndef MAK4_ASSET_PATH_H
#define MAK4_ASSET_PATH_H

/* Requires stdio.h and string.h.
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

#endif
