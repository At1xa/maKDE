/* Requires CoreGraphics/CoreGraphics.h and stddef.h. */
enum mkd_frame_border {
	MKD_BORDER_TOP = 1,
	MKD_BORDER_BOTTOM = 2,
	MKD_BORDER_LEFT = 4,
	MKD_BORDER_RIGHT = 8,
	MKD_BORDER_ALL = 15
};
enum mkd_frame_part {
	MKD_FRAME_CENTER = 0,
	MKD_FRAME_TOP,
	MKD_FRAME_BOTTOM,
	MKD_FRAME_LEFT,
	MKD_FRAME_RIGHT,
	MKD_FRAME_TOPLEFT,
	MKD_FRAME_TOPRIGHT,
	MKD_FRAME_BOTTOMLEFT,
	MKD_FRAME_BOTTOMRIGHT,
	MKD_FRAME_PARTS
};
struct mkd_frame_margins {
	double left, top, right, bottom;
};
struct mkd_frame_piece {
	char *name;
	CGImageRef image;
	double w, h, rgba[4];
	int solid, tile, opaque;
};
struct mkd_frame_piece_rect {
	const struct mkd_frame_piece *piece;
	double x, y, w, h;
};
struct mkd_frame_resolved {
	const struct mkd_frame_piece *parts[MKD_FRAME_PARTS];
	const struct mkd_frame_piece *mask[MKD_FRAME_PARTS];
	int composed;
};
struct mkd_frame_assets;
enum mkd_manifest_kind {
	MKD_MANIFEST_TILE,
	MKD_MANIFEST_FRAME,
	MKD_MANIFEST_INSETS,
	MKD_MANIFEST_MARGINS,
	MKD_MANIFEST_PIECE
};
struct mkd_manifest_entry {
	enum mkd_manifest_kind kind;
	const char *name;
	int flag;
	double vals[4];
};
/* Walks dir/pieces.tsv. Returns 0 on EOF, -1 on I/O or format error, or cb's
 * non-zero return value. */
int mkd_frame_manifest_walk(const char *dir,
                            int (*cb)(const struct mkd_manifest_entry *e,
                                      void *ctx),
                            void *ctx);
struct mkd_frame_assets *mkd_frame_assets_open(const char *dir, char *err,
                                               size_t cap);
struct mkd_frame_assets *mkd_frame_assets_open_side(const char *dir,
                                                      const char *only,
                                                      char *err, size_t cap);
struct mkd_frame_assets *
mkd_frame_assets_open_prefixes(const char *dir, const char *const *prefixes,
                                size_t n, char *err, size_t cap);
void mkd_frame_assets_close(struct mkd_frame_assets *a);
const struct mkd_frame_piece *
mkd_frame_assets_find(const struct mkd_frame_assets *a, const char *name);
unsigned mkd_frame_assets_present_borders(const struct mkd_frame_assets *a,
                                          const char *prefix);
int mkd_frame_assets_resolve(const struct mkd_frame_assets *a,
                             const char *side, struct mkd_frame_resolved *out);
int mkd_frame_layout_resolved(const struct mkd_frame_resolved *r, double w,
                              double h, unsigned borders,
                              struct mkd_frame_piece_rect out[9],
                              struct mkd_frame_piece_rect mask[9], char *err,
                              size_t cap);
int mkd_frame_assets_margins(const struct mkd_frame_assets *a, const char *p,
                              struct mkd_frame_margins *out);
int mkd_frame_assets_composed(const struct mkd_frame_assets *a,
                               const char *side);
int mkd_frame_assets_layout(const struct mkd_frame_assets *a,
                             const char *side, double w, double h,
                             unsigned borders,
                             struct mkd_frame_piece_rect out[9], int *comp,
                             struct mkd_frame_piece_rect mask[9], char *err,
                             size_t cap);
CGContextRef mkd_frame_context(size_t w, size_t h);
CGImageRef mkd_frame_assets_render_mask(const struct mkd_frame_assets *a,
                                        const char *s, double w, double h,
                                        double sc, unsigned b, char *e,
                                        size_t z);
CGImageRef mkd_frame_assets_render_frame(const struct mkd_frame_assets *a,
                                          const char *s, double w, double h,
                                          double sc, unsigned b, char *e,
                                          size_t z);
CGImageRef mkd_frame_assets_render_borders(const struct mkd_frame_assets *a,
                                            const char *s, double w, double h,
                                            double sc, unsigned b, char *e,
                                            size_t z);
CGImageRef mkd_frame_assets_render(const struct mkd_frame_assets *a,
                                    const char *s, double w, double h,
                                    double sc, double *xp, double *yp, char *e,
                                    size_t z);
int mkd_frame_save_png(CGImageRef img, const char *path, char *e, size_t z);
