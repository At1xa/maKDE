/* Requires CoreGraphics/CoreGraphics.h and stddef.h. */
enum mak4_frame_border {
	MAK4_BORDER_TOP = 1,
	MAK4_BORDER_BOTTOM = 2,
	MAK4_BORDER_LEFT = 4,
	MAK4_BORDER_RIGHT = 8,
	MAK4_BORDER_ALL = 15
};
enum mak4_frame_part {
	MAK4_FRAME_CENTER = 0,
	MAK4_FRAME_TOP,
	MAK4_FRAME_BOTTOM,
	MAK4_FRAME_LEFT,
	MAK4_FRAME_RIGHT,
	MAK4_FRAME_TOPLEFT,
	MAK4_FRAME_TOPRIGHT,
	MAK4_FRAME_BOTTOMLEFT,
	MAK4_FRAME_BOTTOMRIGHT,
	MAK4_FRAME_PARTS
};
struct mak4_frame_margins {
	double left, top, right, bottom;
};
struct mak4_frame_piece {
	char *name;
	CGImageRef image;
	double w, h, rgba[4];
	int solid, tile;
};
struct mak4_frame_piece_rect {
	const struct mak4_frame_piece *piece;
	double x, y, w, h;
};
struct mak4_frame_assets;
int mak4_frame_piece(CGImageRef image, double rgba[4]);
struct mak4_frame_assets *mak4_frame_assets_open(const char *dir, char *err,
                                                 size_t cap);
struct mak4_frame_assets *mak4_frame_assets_open_side(const char *dir,
                                                      const char *only,
                                                      char *err, size_t cap);
struct mak4_frame_assets *
mak4_frame_assets_open_prefixes(const char *dir, const char *const *prefixes,
                                size_t n, char *err, size_t cap);
void mak4_frame_assets_close(struct mak4_frame_assets *a);
const struct mak4_frame_piece *
mak4_frame_assets_find(const struct mak4_frame_assets *a, const char *name);
int mak4_frame_assets_margins(const struct mak4_frame_assets *a, const char *p,
                              struct mak4_frame_margins *out);
int mak4_frame_assets_insets(const struct mak4_frame_assets *a, const char *p,
                             struct mak4_frame_margins *out);
int mak4_frame_assets_composed(const struct mak4_frame_assets *a,
                               const char *side);
int mak4_frame_assets_layout(const struct mak4_frame_assets *a,
                             const char *side, double w, double h,
                             unsigned borders,
                             struct mak4_frame_piece_rect out[9], int *comp,
                             struct mak4_frame_piece_rect mask[9], char *err,
                             size_t cap);
CGContextRef mak4_frame_context(size_t w, size_t h);
void mak4_frame_draw_piece(CGContextRef ctx, const struct mak4_frame_piece *p,
                           CGRect top, double height, double scale);
CGImageRef mak4_frame_assets_render_mask(const struct mak4_frame_assets *a,
                                         const char *s, double w, double h,
                                         double sc, unsigned b, char *e,
                                         size_t z);
CGImageRef mak4_frame_assets_render_frame(const struct mak4_frame_assets *a,
                                          const char *s, double w, double h,
                                          double sc, unsigned b, char *e,
                                          size_t z);
CGImageRef mak4_frame_assets_render_borders(const struct mak4_frame_assets *a,
                                            const char *s, double w, double h,
                                            double sc, unsigned b, char *e,
                                            size_t z);
CGImageRef mak4_frame_assets_render(const struct mak4_frame_assets *a,
                                    const char *s, double w, double h,
                                    double sc, double *xp, double *yp, char *e,
                                    size_t z);
int mak4_frame_save_png(CGImageRef img, const char *path, char *e, size_t z);
