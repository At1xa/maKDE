/* Measured fitting shared by appicon (--size match) and foldericon.
 * Requires limits.h, objc/objc.h, icon-cache.h, and util.h. */

#define MAK4_BODY_ALPHA 128

struct mak4_icon_fit_info {
	char fit[32];
	char image[PATH_MAX];
	char target[PATH_MAX];
};

void mak4_icon_app_path(const char *arg, int require_valid, char *out,
                        size_t cap);
id mak4_icon_new_icon(id url_or_type, const char *init);
id mak4_icon_target_icon(const char *target, int strict);
void mak4_icon_target_digest(const char *target, char *out, size_t cap);

int mak4_icon_read_fit(const char *dir, struct mak4_icon_fit_info *out,
                       int strict);
void mak4_icon_prepare_fit(const struct mak4_icon_fit_info *info,
                           const char *output);
int mak4_icon_update_fit(const char *dir, int warm,
                         const struct mak4_icon_cache_index *index);
void mak4_icon_forget_names(const char *dir, const struct vec *names);

void mak4_icon_inspect_target(const char *target);
int mak4_icon_dispatch_common(const char *cmd, int argc, char **argv,
                              int parallel, int *out_status,
                              void (*on_small)(const char *dir));
