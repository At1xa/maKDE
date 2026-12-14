/* WindowServer native menu-bar theming (C99, OBJC_FREE).
 * Requires CoreGraphics/CGGeometry.h, stddef.h, stdint.h, stdio.h.
 */
struct mak4_style_cfg {
	double bg[4], fg[4], accent[4], border[4];
	double border_width, height, radius, blur, opacity;
	int dark, dark_explicit, has_bg_alpha, has_border;
	char assets[512];
};

struct mak4_style_test_env {
	/* QFA upd/rsh/pkt, Solarium upd/rsh/pkt, shared und/drk */
	uint32_t *sites[8];
	uint32_t orig[8][4];
	void (*walk)(void (^)(void *));
	void (*set_rebuild)(void *, uint64_t);
	void (*rebuild)(void);
	void (*clear_shadow)(void *);
	void (*update_opaque)(void *);
};

void mak4_style_defaults(struct mak4_style_cfg *cfg);
double mak4_style_effective_alpha(const struct mak4_style_cfg *cfg);
int mak4_style_parse_json(const char *json, struct mak4_style_cfg *out,
                          const char **err);
int mak4_style_ctx_kind(void *ctx);
int mak4_style_verify_skylight(const char **err);
int mak4_style_installed(void);
int mak4_style_cmd(const char *cmd, FILE *out, const char **err);
int mak4_style_retire(const char **err);
void mak4_style_destroy(void);
void mak4_style_test_bind(const struct mak4_style_test_env *env);
void mak4_style_test_reset(void);
