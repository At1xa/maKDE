/* Shared IconServices cache access for appicon and foldericon.
 * Requires stddef.h, CoreGraphics/CoreGraphics.h, objc/objc.h,
 * icon-bitmap.h, and util.h. */

#define MAK4_ICON_STORE "/Library/Caches/com.apple.iconservices.store"
#define MAK4_THEME_TAG "org.mak4.icon-theme"
#define MAK4_ICON_ERRSZ 256

struct mak4_icon_bytes {
	unsigned char *data;
	size_t len;
};

struct mak4_icon_canvas {
	struct mak4_icon_bytes bytes;
	CGContextRef context;
	int width;
	int height;
};

struct mak4_icon_record {
	char name[44];
	char before[65];
	char after[65];
};

struct mak4_icon_records {
	struct mak4_icon_record *items;
	size_t count;
};

struct mak4_icon_backup_item {
	char name[44];
	char before[65];
	char after[65];
	struct mak4_icon_bytes replacement;
};

struct mak4_icon_backup_list {
	struct mak4_icon_backup_item *items;
	size_t count;
	size_t cap;
};

struct mak4_icon_index_entry {
	char *digest;
	struct vec names;
};

struct mak4_icon_cache_index {
	struct mak4_icon_index_entry *items;
	size_t count;
	size_t cap;
};

void mak4_icon_normalize_path(const char *path, char *out, size_t cap);
void mak4_icon_store_path(const char *path, char *out, size_t cap);
void mak4_icon_resolve_path(const char *stored, char *out, size_t cap);
void mak4_icon_join(char *out, size_t cap, const char *dir, const char *rel);
int mak4_icon_exists(const char *path);
int mak4_icon_is_dir(const char *path);
int mak4_icon_is_reg(const char *path);
void mak4_icon_sha256(const unsigned char *data, size_t len, char out[65]);

void *mak4_icon_init(void);
id mak4_icon_cls(const char *name);
void mak4_icon_supports(id obj, const char *sel);
const char *mak4_icon_text(id obj);
id mak4_icon_url(const char *path);

void mak4_icon_bytes_free(struct mak4_icon_bytes *b);
int mak4_icon_read(const char *path, struct mak4_icon_bytes *out, char *err,
                   size_t errcap);
void mak4_icon_must_read(const char *path, struct mak4_icon_bytes *out);
int mak4_icon_write(const char *path, const unsigned char *data, size_t len,
                    char *err, size_t errcap);

struct mak4_icon_bitmap mak4_icon_header(const struct mak4_icon_bytes *b);
struct mak4_icon_bytes mak4_icon_cache_pixels(const struct mak4_icon_bytes *b,
                                              struct mak4_icon_bitmap *hdr);
CGRect mak4_icon_cache_bounds(const struct mak4_icon_bytes *b, int min_alpha);
CGRect mak4_icon_image_bounds(CGImageRef image, int min_alpha);
struct mak4_icon_canvas
mak4_icon_canvas_create(const struct mak4_icon_bytes *old_bytes);

int mak4_icon_set_add(struct vec *set, const char *val);
int mak4_icon_set_has(const struct vec *set, const char *val);
void mak4_icon_read_tokens(const char *dir, const char *file, struct vec *out);

void mak4_icon_cache_index_free(struct mak4_icon_cache_index *idx);
void mak4_icon_cache_index_read(struct mak4_icon_cache_index *out);
const struct vec *
mak4_icon_cache_index_find(const struct mak4_icon_cache_index *idx,
                           const char *digest);

void mak4_icon_cache_names(id icon, int warm, const long *bg_styles, size_t nbg,
                           struct vec *out);
int mak4_icon_valid_name(const char *s);
void mak4_icon_unlink_entries(const struct vec *names);

void mak4_icon_records_free(struct mak4_icon_records *rs);
int mak4_icon_read_records(const char *dir, struct mak4_icon_records *out,
                           char *err, size_t errcap);
void mak4_icon_must_read_records(const char *dir,
                                 struct mak4_icon_records *out);

void mak4_icon_backup_list_free(struct mak4_icon_backup_list *list);
void mak4_icon_backup_list_put(struct mak4_icon_backup_list *list,
                               const char *name, const char *before,
                               unsigned char *data, size_t len);
void mak4_icon_save_backup(const char *output,
                           const struct mak4_icon_backup_list *list);

int mak4_icon_change(const char *dir, int restore, size_t *out_count,
                     char *err, size_t errcap);
int mak4_icon_expand(const char *dir, size_t *out_done, char *err,
                     size_t errcap);
void mak4_icon_each_parallel(int n,
                             int (*fn)(int idx, void *ctx, char *err,
                                       size_t errcap),
                             void *ctx);
int mak4_icon_verify(const char *dir, int restored, size_t *out_good,
                     char *err, size_t errcap);
const char *mak4_icon_apply_state(const char *dir, const struct vec *live);
void mak4_icon_render(id icon, const char *output, int size);
