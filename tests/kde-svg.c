/* Unit and pixel-level tests for src/kde-svg.c and aurorae-export.c. */
#define _DARWIN_C_SOURCE
#include <cairo.h>
#include <dispatch/dispatch.h>
#include <fcntl.h>
#include <limits.h>
#include <math.h>
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#include <zlib.h>

static jmp_buf aurorae_jmp;
static int aurorae_jmp_active;

static void __attribute__((noreturn, format(printf, 1, 2)))
aurorae_die(const char *fmt, ...)
{
	(void)fmt;
	if (aurorae_jmp_active)
		longjmp(aurorae_jmp, 1);
	exit(1);
}

#define argv0 aurorae_argv0
#define main aurorae_main
#define die aurorae_die
#include "../src/buttons/aurorae-export.c"
#undef die
#undef main
#undef argv0
#undef SN

void die(const char *fmt, ...) __attribute__((noreturn, format(printf, 1, 2)));

#include "helpers.h"

char *argv0 = "kde-svg-test";

static int
run_aurorae(int argc, char **argv)
{
	int so, se, dn;
	volatile int rc;

	fflush(stdout);
	fflush(stderr);
	so = dup(STDOUT_FILENO);
	se = dup(STDERR_FILENO);
	dn = open("/dev/null", O_WRONLY);
	CHECK(so >= 0 && se >= 0 && dn >= 0);
	CHECK(dup2(dn, STDOUT_FILENO) >= 0 && dup2(dn, STDERR_FILENO) >= 0);
	close(dn);
	aurorae_jmp_active = 1;
	if (setjmp(aurorae_jmp) == 0)
		rc = aurorae_main(argc, argv);
	else
		rc = 1;
	aurorae_jmp_active = 0;
	fflush(stdout);
	fflush(stderr);
	CHECK(dup2(so, STDOUT_FILENO) >= 0 && dup2(se, STDERR_FILENO) >= 0);
	close(so);
	close(se);
	return rc;
}

static int
files_eq_in(const char *dir, const char *a, const char *b)
{
	char *pa = pathf("%s/%s", dir, a), *pb = pathf("%s/%s", dir, b);
	size_t la = 0, lb = 0;
	char *ba = test_read_alloc(pa, &la), *bb = test_read_alloc(pb, &lb);
	int eq = ba && bb && la == lb && memcmp(ba, bb, la) == 0;

	free(ba);
	free(bb);
	free(pa);
	free(pb);
	return eq;
}

struct gcd_render_ctx {
	const char *svg_path;
	const char *css;
	const char *out_dir;
	int *ok;
};

static int
write_gz(const char *path, const char *text)
{
	gzFile f = gzopen(path, "wb");
	size_t n = strlen(text);
	int w;

	if (!f)
		return 0;
	w = gzwrite(f, text, (unsigned)n);
	if (gzclose(f) != Z_OK || w != (int)n)
		return 0;
	return 1;
}

static void
write_rel(const char *dir, const char *rel, const char *txt)
{
	char *p = pathf("%s/%s", dir, rel), *s = copy_string(p), *sl;

	if ((sl = strrchr(s, '/')) && sl != s) {
		*sl = '\0';
		mkdir_p(s);
	}
	mkd_write_text(p, txt);
	free(s);
	free(p);
}

static uint32_t
get_be32(const unsigned char *p)
{
	return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
	       ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static int
inspect_png(const char *path, int *out_w, int *out_h, int *out_bpc,
            int *out_ct, uint16_t **out_rgba16)
{
	static const unsigned char sig[8] = { 0x89, 0x50, 0x4e, 0x47,
	                                      0x0d, 0x0a, 0x1a, 0x0a };
	unsigned char *buf = NULL, *idat = NULL, *raw = NULL;
	size_t len = 0, pos = 8, idat_len = 0, row_len, raw_len;
	uLongf dest_len;
	uint16_t *px = NULL;
	FILE *fp;
	long fsz;
	int w = 0, h = 0, bpc = 0, ct = 0, ok = 0, y, x, c;

	if (out_rgba16)
		*out_rgba16 = NULL;
	if (!(fp = fopen(path, "rb")))
		return 0;
	if (fseek(fp, 0, SEEK_END) != 0 || (fsz = ftell(fp)) < 33 ||
	    fseek(fp, 0, SEEK_SET) != 0) {
		fclose(fp);
		return 0;
	}
	len = (size_t)fsz;
	buf = emalloc(len);
	if (fread(buf, 1, len, fp) != len) {
		fclose(fp);
		free(buf);
		return 0;
	}
	fclose(fp);
	if (memcmp(buf, sig, sizeof(sig)) != 0)
		goto done;
	while (pos + 12 <= len) {
		uint32_t clen = get_be32(buf + pos);
		const unsigned char *type = buf + pos + 4;
		const unsigned char *data = buf + pos + 8;
		uLong crc;

		if (pos + 12 + (size_t)clen > len)
			goto done;
		crc = crc32(0L, Z_NULL, 0);
		crc = crc32(crc, type, 4 + (uInt)clen);
		if ((uint32_t)crc != get_be32(data + clen))
			goto done;
		if (!memcmp(type, "IHDR", 4) && clen == 13) {
			w = (int)get_be32(data);
			h = (int)get_be32(data + 4);
			bpc = data[8];
			ct = data[9];
		} else if (!memcmp(type, "IDAT", 4) && clen > 0) {
			idat = erealloc(idat, idat_len + clen);
			memcpy(idat + idat_len, data, clen);
			idat_len += clen;
		} else if (!memcmp(type, "IEND", 4)) {
			ok = (w > 0 && h > 0);
			break;
		}
		pos += 12 + (size_t)clen;
	}
	if (!ok || !out_rgba16 || bpc != 16 || ct != 6 || idat_len == 0)
		goto done;
	row_len = 1 + (size_t)w * 8;
	raw_len = (size_t)h * row_len;
	raw = emalloc(raw_len);
	dest_len = (uLongf)raw_len;
	if (uncompress(raw, &dest_len, idat, (uLong)idat_len) != Z_OK ||
	    dest_len != raw_len) {
		ok = 0;
		goto done;
	}
	px = emalloc((size_t)w * (size_t)h * 4 * sizeof(*px));
	for (y = 0; y < h; y++) {
		unsigned char *row = raw + (size_t)y * row_len;
		unsigned char filt = row[0], *d = row + 1;

		if (filt != 0 && filt != 1) {
			ok = 0;
			goto done;
		}
		if (filt == 1)
			for (x = 8; x < w * 8; x++)
				d[x] = (unsigned char)(d[x] + d[x - 8]);
		for (x = 0; x < w; x++)
			for (c = 0; c < 4; c++) {
				size_t bi = (size_t)x * 8 + (size_t)c * 2;

				px[((size_t)y * (size_t)w + (size_t)x) * 4 +
				   (size_t)c] =
					(uint16_t)(((uint16_t)d[bi] << 8) |
					           d[bi + 1]);
			}
	}
	*out_rgba16 = px;
	px = NULL;
done:
	if (out_w)
		*out_w = w;
	if (out_h)
		*out_h = h;
	if (out_bpc)
		*out_bpc = bpc;
	if (out_ct)
		*out_ct = ct;
	free(px);
	free(raw);
	free(idat);
	free(buf);
	return ok;
}

static void
pixel_argb(cairo_surface_t *surf, int x, int y, int *a, int *r, int *g, int *b)
{
	int stride = cairo_image_surface_get_stride(surf);
	unsigned char *data = cairo_image_surface_get_data(surf);
	cairo_format_t fmt = cairo_image_surface_get_format(surf);
	uint32_t px;

	cairo_surface_flush(surf);
	if (fmt == CAIRO_FORMAT_RGBA128F) {
		const float *fp = (const float *)(data + y * stride) + x * 4;
		*r = (int)lroundf(fp[0] * 255.f);
		*g = (int)lroundf(fp[1] * 255.f);
		*b = (int)lroundf(fp[2] * 255.f);
		*a = (int)lroundf(fp[3] * 255.f);
		return;
	}
	memcpy(&px, data + y * stride + x * 4, sizeof(px));
	*a = (int)((px >> 24) & 0xff);
	*r = (int)((px >> 16) & 0xff);
	*g = (int)((px >> 8) & 0xff);
	*b = (int)(px & 0xff);
}

static int
verify_uniform_layer(const struct kde_svg *svg, const char *id, int w, int h,
                     int check_rgb, int er, int eg, int eb)
{
	cairo_surface_t *surf;
	cairo_t *cr;
	struct kde_rect dst = { 0.0, 0.0, (double)w, (double)h };
	int ok, ca, crv, cgv, cbv, pr, pg, pb, y, x;
	int uniform = 1, rgb_ok = 1;

	surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
	if (cairo_surface_status(surf) != CAIRO_STATUS_SUCCESS) {
		cairo_surface_destroy(surf);
		return 0;
	}
	cr = cairo_create(surf);
	ok = kde_svg_paint(svg, cr, id, dst);
	cairo_destroy(cr);
	if (!ok) {
		cairo_surface_destroy(surf);
		return 0;
	}
	pixel_argb(surf, w / 2, h / 2, &ca, &crv, &cgv, &cbv);
	if (ca <= 0) {
		cairo_surface_destroy(surf);
		return 0;
	}
	for (y = 0; y < h; y++) {
		for (x = 0; x < w; x++) {
			int a, r, g, b;

			pixel_argb(surf, x, y, &a, &r, &g, &b);
			if (a != ca)
				uniform = 0;
		}
	}
	if (check_rgb) {
		pr = (int)lround((double)er * (double)ca / 255.0);
		pg = (int)lround((double)eg * (double)ca / 255.0);
		pb = (int)lround((double)eb * (double)ca / 255.0);
		if (abs(crv - pr) > 2 || abs(cgv - pg) > 2 ||
		    abs(cbv - pb) > 2)
			rgb_ok = 0;
	}
	cairo_surface_destroy(surf);
	return uniform && rgb_ok;
}

static void
gcd_worker(void *ctx, size_t idx)
{
	struct gcd_render_ctx *g = ctx;
	char out_path[PATH_MAX], err[256] = "";

	snprintf(out_path, sizeof(out_path), "%s/par-%zu.png", g->out_dir,
	         idx);
	g->ok[idx] = kde_svg_render_icon(g->svg_path, g->css, 32, out_path,
	                                 err, sizeof(err));
}

int
main(void)
{
	const char *base_tmp = getenv("TMPDIR");
	char tmpl[PATH_MAX], *root;
	char data_dir[PATH_MAX], plasma_c[PATH_MAX], scheme_c[PATH_MAX];
	char light_c[PATH_MAX], env_c[PATH_MAX];

	unsetenv("MKD_COLOR_SCHEME");
	unsetenv("MKD_ACCENT_COLOR");
	if (!base_tmp || !*base_tmp)
		base_tmp = "/tmp";
	snprintf(tmpl, sizeof(tmpl), "%s/mkd-kde-svg-XXXXXX", base_tmp);
	if (!(root = mkdtemp(tmpl)))
		die("mkdtemp:");
	snprintf(data_dir, sizeof(data_dir), "%s/data", root);
	snprintf(plasma_c, sizeof(plasma_c), "%s/plasma-dark.colors", root);
	snprintf(scheme_c, sizeof(scheme_c), "%s/BreezeDark.colors", root);
	snprintf(light_c, sizeof(light_c), "%s/plasma-light.colors", root);
	snprintf(env_c, sizeof(env_c), "%s/color-schemes/EnvScheme.colors",
	         data_dir);
	setenv("MKD_DATA_DIR", data_dir, 1);

	mkd_write_text(plasma_c, "[Colors:Window]\n"
	                          "BackgroundNormal=32,35,38\n"
	                          "ForegroundNormal=252,252,252\n"
	                          "[Colors:Button]\n"
	                          "BackgroundNormal=41,44,48\n"
	                          "ForegroundNormal=252,252,252\n"
	                          "[Colors:Selection]\n"
	                          "ForegroundNormal=252,252,252\n");
	mkd_write_text(scheme_c, "[Colors:Button]\n"
	                          "BackgroundNormal=41,44,48\n"
	                          "DecorationFocus=61,174,233\n"
	                          "DecorationHover=61,174,233\n"
	                          "ForegroundActive=61,174,233\n"
	                          "ForegroundNormal=252,252,252\n"
	                          "[Colors:Selection]\n"
	                          "BackgroundNormal=61,174,233\n"
	                          "ForegroundNormal=252,252,252\n"
	                          "[Colors:View]\n"
	                          "BackgroundNormal=20,22,24\n"
	                          "DecorationFocus=61,174,233\n"
	                          "DecorationHover=61,174,233\n"
	                          "ForegroundNormal=252,252,252\n"
	                          "[Colors:Window]\n"
	                          "BackgroundNormal=32,35,38\n"
	                          "DecorationFocus=61,174,233\n"
	                          "DecorationHover=61,174,233\n"
	                          "ForegroundActive=61,174,233\n"
	                          "ForegroundNormal=252,252,252\n");
	mkd_write_text(light_c, "[Colors:Window]\n"
	                         "BackgroundNormal=239,240,241\n"
	                         "ForegroundNormal=35,38,41\n");
	write_rel(data_dir, "color-schemes/EnvScheme.colors",
	          "[Colors:Window]\nDecorationFocus=17,187,102\n"
	          "DecorationHover=85,221,153\nForegroundActive=17,187,102\n"
	          "[Colors:Selection]\nBackgroundNormal=17,187,102\n");

	check_section("Layered KColorScheme stylesheet resolution");
	{
		static const struct {
			const char *needle, *msg;
		} css_checks[] = {
			{ ".ColorScheme-Background{color:#202326;}",
			  "plasma Window BackgroundNormal overrides base" },
			{ ".ColorScheme-Text{color:#fcfcfc;}",
			  "plasma Window ForegroundNormal overrides base" },
			{ ".ColorScheme-Focus{color:#3daee9;}",
			  "unprefixed Focus preserved from scheme layer" },
			{ ".ColorScheme-Hover{color:#3daee9;}",
			  "unprefixed Hover preserved from scheme layer" },
			{ ".ColorScheme-ButtonFocus{color:#3daee9;}",
			  "ButtonFocus preserved from scheme layer" },
			{ ".ColorScheme-ButtonHover{color:#3daee9;}",
			  "ButtonHover preserved from scheme layer" },
			{ ".ColorScheme-ViewFocus{color:#3daee9;}",
			  "ViewFocus preserved from scheme layer" },
			{ ".ColorScheme-ViewHover{color:#3daee9;}",
			  "ViewHover preserved from scheme layer" },
			{ ".ColorScheme-Highlight{color:#3daee9;}",
			  "Highlight preserved from scheme layer" },
			{ ".ColorScheme-ActiveText{color:#3daee9;}",
			  "ActiveText preserved from scheme layer" },
			{ ".ColorScheme-Accent{color:#3daee9;}",
			  "Accent defaults to Selection/BackgroundNormal" },
		};
		char *css =
			kde_stylesheet(plasma_c, scheme_c, NULL, NULL, NULL);
		char *def_css = kde_stylesheet(NULL, NULL, NULL, NULL, NULL);
		char *env_css;
		size_t k;

		for (k = 0; k < sizeof(css_checks) / sizeof(*css_checks); k++)
			check_that(strstr(css, css_checks[k].needle) != NULL,
			           css_checks[k].msg);
		check_that(
			strstr(def_css,
			       ".ColorScheme-Background{color:#eff0f1;}") !=
					NULL &&
				strstr(def_css,
				       ".ColorScheme-Text{color:#232629;}") !=
					NULL &&
				strstr(def_css,
				       ".ColorScheme-Focus{color:#3daee9;}") !=
					NULL &&
				strstr(def_css,
				       ".ColorScheme-Hover{color:#93cee9;}") !=
					NULL,
			"NULL layers produce full KDE Breeze defaults");

		setenv("MKD_COLOR_SCHEME", "EnvScheme", 1);
		env_css = kde_stylesheet(plasma_c, NULL, NULL, NULL, NULL);
		unsetenv("MKD_COLOR_SCHEME");
		check_that(strstr(env_css,
		                  ".ColorScheme-Focus{color:#11bb66;}") !=
		                           NULL &&
		                   strstr(env_css,
		                          ".ColorScheme-Background{color:"
		                          "#202326;}") != NULL,
		           "MKD_COLOR_SCHEME supplies missing focus under "
		           "plasma layer");
		free(css);
		free(def_css);
		free(env_css);
	}

	check_section("Custom accent color parsing and override");
	{
		static const char *const wants[9] = {
			".ColorScheme-Focus{color:#e93d58;}",
			".ColorScheme-ButtonFocus{color:#e93d58;}",
			".ColorScheme-ViewFocus{color:#e93d58;}",
			".ColorScheme-Highlight{color:#e93d58;}",
			".ColorScheme-ActiveText{color:#e93d58;}",
			".ColorScheme-Accent{color:#e93d58;}",
			".ColorScheme-Hover{color:#ef6e82;}",
			".ColorScheme-ButtonHover{color:#ef6e82;}",
			".ColorScheme-ViewHover{color:#ef6e82;}",
		};
		struct kde_rgb rgb;
		char *c1, *c2, *c3, *c4;
		size_t k;

		check_that(kde_parse_color("#e93d58", &rgb) && rgb.r == 233 &&
		                   rgb.g == 61 && rgb.b == 88,
		           "parses #RRGGBB");
		check_that(kde_parse_color("e93d58", &rgb) && rgb.r == 233 &&
		                   rgb.g == 61 && rgb.b == 88,
		           "parses bare RRGGBB");
		check_that(kde_parse_color(" 233 , 61 , 88 ", &rgb) &&
		                   rgb.r == 233 && rgb.g == 61 && rgb.b == 88,
		           "parses R,G,B");
		check_that(kde_parse_color("255, 255, 255, 252", &rgb) &&
		                   rgb.r == 255 && rgb.g == 255 &&
		                   rgb.b == 255,
		           "parses R,G,B,A");
		check_that(!kde_parse_color("", &rgb) &&
		                   !kde_parse_color("#12345", &rgb) &&
		                   !kde_parse_color("#gggggg", &rgb) &&
		                   !kde_parse_color("256,0,0", &rgb) &&
		                   !kde_parse_color("1,2", &rgb) &&
		                   !kde_parse_color("1,2,3,256", &rgb) &&
		                   !kde_parse_color("1,2,3,4,5", &rgb) &&
		                   !kde_parse_color("1,2,3x", &rgb),
		           "rejects malformed color strings");

		c1 = kde_stylesheet(plasma_c, scheme_c, "#e93d58", NULL, NULL);
		c2 = kde_stylesheet(plasma_c, scheme_c, "e93d58", NULL, NULL);
		c3 = kde_stylesheet(plasma_c, scheme_c, "233,61,88", NULL,
		                    NULL);
		setenv("MKD_ACCENT_COLOR", "#e93d58", 1);
		c4 = kde_stylesheet(plasma_c, scheme_c, NULL, NULL, NULL);
		unsetenv("MKD_ACCENT_COLOR");

		check_that(strcmp(c1, c2) == 0 && strcmp(c1, c3) == 0 &&
		                   strcmp(c1, c4) == 0,
		           "#RRGGBB, RRGGBB, R,G,B, and MKD_ACCENT_COLOR "
		           "match");
		for (k = 0; k < 9; k++)
			check_that(strstr(c1, wants[k]) != NULL,
			           k < 6 ? "accent sets Focus/Highlight/"
			                   "ActiveText/Accent" :
			                   "accent sets blended Hover tint");
		free(c1);
		free(c2);
		free(c3);
		free(c4);
	}

	check_section("Zero-seam non-integer scaling in kde_svg_paint");
	{
		char svg_path[PATH_MAX], *css;
		struct kde_svg *svg;

		snprintf(svg_path, sizeof(svg_path), "%s/seam.svg", root);
		mkd_write_text(
			svg_path,
			"<svg xmlns=\"http://www.w3.org/2000/svg\" "
			"viewBox=\"0 0 144 126\">\n"
			"<style id=\"current-color-scheme\" type=\"text/css\">"
			".ColorScheme-ButtonFocus{color:#000;}</style>\n"
			"<g id=\"north-focus-center\" opacity=\"0.45\">\n"
			"  <rect x=\"41\" y=\"25\" width=\"26\" height=\"13\" "
			"class=\"ColorScheme-ButtonFocus\" "
			"fill=\"currentColor\"/>\n"
			"</g>\n"
			"<g id=\"north-focus-matrix\" "
			"class=\"ColorScheme-ButtonFocus\" "
			"transform=\"matrix(.96296296 0 0 -1 36.185185 "
			"42.1)\" fill=\"currentColor\" opacity=\".45\">\n"
			"  <path class=\"ColorScheme-ButtonFocus\" "
			"d=\"m5 4.1h27v13h-27z\" fill=\"currentColor\"/>\n"
			"</g>\n"
			"</svg>\n");
		css = kde_stylesheet(plasma_c, scheme_c, NULL, NULL, NULL);
		svg = kde_svg_open_css(svg_path, css);
		check_that(svg != NULL, "opens synthetic opacity-group SVG");
		if (svg) {
			check_that(
				verify_uniform_layer(svg, "north-focus-center",
				                     72, 60, 1, 61, 174, 233),
				"72x60 non-integer rect layer has uniform "
				"alpha (zero ghost border)");
			check_that(
				verify_uniform_layer(svg, "north-focus-matrix",
				                     72, 60, 1, 61, 174, 233),
				"72x60 non-integer matrix-path layer has "
				"uniform alpha");
			check_that(
				verify_uniform_layer(svg, "north-focus-center",
				                     52, 26, 1, 61, 174, 233),
				"52x26 integer fast path renders cleanly");
			kde_svg_close(svg);
		}
		free(css);
	}

	check_section("Cropped stretch, 16-bit PNG export and theme fallback");
	{
		char cp[PATH_MAX], cpng[PATH_MAX], mpng[PATH_MAX];
		char kpng[PATH_MAX], kd[PATH_MAX];
		struct kde_svg *csvg, *lsvg;
		cairo_surface_t *cs;
		struct vec ch = { 0 };
		uint16_t *px16 = NULL, *mpx16 = NULL;
		int y, x, pw, ph, bpc, ct, rev = 0, flat_row = 1, alpha_ok = 1;
		int a0, r0, g0, b0;

		snprintf(cp, sizeof(cp), "%s/crop.svg", root);
		snprintf(cpng, sizeof(cpng), "%s/crop.png", root);
		snprintf(mpng, sizeof(mpng), "%s/mirror.png", root);
		snprintf(kpng, sizeof(kpng), "%s/mask.png", root);
		mkd_write_text(
			cp,
			"<svg xmlns=\"http://www.w3.org/2000/svg\" "
			"width=\"100\" height=\"40\" viewBox=\"0 0 100 40\">"
			"<defs><linearGradient id=\"g\" x1=\"0\" y1=\"0\" "
			"x2=\"0\" y2=\"1\"><stop offset=\"0\" "
			"stop-color=\"#fff\" stop-opacity=\"0.7\"/>"
			"<stop offset=\"1\" stop-color=\"#000\" "
			"stop-opacity=\"0.7\"/></linearGradient>"
			"<linearGradient id=\"gh\" x1=\"0\" y1=\"0\" "
			"x2=\"1\" y2=\"0\"><stop offset=\"0\" "
			"stop-color=\"#fff\" stop-opacity=\"0.7\"/>"
			"<stop offset=\"1\" stop-color=\"#000\" "
			"stop-opacity=\"0.7\"/></linearGradient></defs>"
			"<rect x=\"0\" y=\"0\" width=\"18\" height=\"40\" "
			"fill=\"#ff0000\"/>"
			"<rect id=\"north-center\" x=\"18.25\" y=\"5.5\" "
			"width=\"5\" height=\"7\" fill=\"url(#g)\"/>"
			"<rect id=\"horiz\" x=\"30\" y=\"5\" "
			"width=\"10\" height=\"8\" fill=\"url(#gh)\"/>"
			"<rect id=\"mask-center\" x=\"50\" y=\"5\" "
			"width=\"10\" height=\"8\" fill=\"#000000\"/></svg>");
		csvg = kde_svg_open_css(cp, NULL);
		check_that(csvg && kde_svg_render_png(csvg, "north-center",
		                                      256, 64, cpng, 0, NULL),
		           "renders 256x64 cropped gradient piece");
		check_that(inspect_png(cpng, &pw, &ph, &bpc, &ct, &px16) &&
		                   pw == 256 && ph == 64 && bpc == 16 &&
		                   ct == 6 && px16 != NULL,
		           "gradient piece writes valid 16-bit RGBA PNG");
		if (px16) {
			uint16_t prev = px16[128 * 4];

			for (y = 0; y < 64; y++) {
				size_t row = (size_t)y * 256 * 4;
				uint16_t cur = px16[row + 128 * 4];

				if (cur > prev)
					rev++;
				prev = cur;
				for (x = 0; x < 16; x++) {
					size_t i = row + (size_t)x * 4;

					if (px16[i] != px16[row] ||
					    px16[i + 3] != px16[row + 3])
						flat_row = 0;
				}
				if (abs((int)px16[row + 3] - 45875) > 2)
					alpha_ok = 0;
			}
			check_that(rev == 0 && flat_row && alpha_ok &&
			                   abs((int)px16[0] - (int)px16[2]) <=
			                           1 &&
			                   px16[0] > 64000 &&
			                   px16[(size_t)63 * 256 * 4] < 2000,
			           "16-bit PNG has 0 reversals, exact 0.7 "
			           "alpha, zero halo, zero Bayer pattern");
			free(px16);
		}
		cs = cairo_image_surface_create_from_png(cpng);
		check_that(cairo_surface_status(cs) == CAIRO_STATUS_SUCCESS &&
		                   cairo_image_surface_get_format(cs) ==
		                           CAIRO_FORMAT_RGBA128F &&
		                   cairo_image_surface_get_width(cs) == 256 &&
		                   cairo_image_surface_get_height(cs) == 64,
		           "libpng/cairo decodes written 16-bit PNG as "
		           "RGBA128F");
		if (cairo_surface_status(cs) == CAIRO_STATUS_SUCCESS &&
		    cairo_image_surface_get_format(cs) ==
		            CAIRO_FORMAT_RGBA128F) {
			const float *fp =
				(const float *)cairo_image_surface_get_data(
					cs);
			int fs = cairo_image_surface_get_stride(cs) /
			         (int)sizeof(float);

			check_that(fabsf(fp[3] - 0.7f) < 0.002f &&
			                   fp[0] > 0.65f &&
			                   fp[63 * fs] < 0.05f,
			           "libpng/cairo RGBA128F pixels match 0.7 "
			           "alpha gradient");
		}
		cairo_surface_destroy(cs);

		check_that(kde_svg_render_png(csvg, "horiz", 64, 16, mpng, 1,
		                              NULL) &&
		                   inspect_png(mpng, &pw, &ph, &bpc, &ct,
		                               &mpx16) &&
		                   bpc == 16 && mpx16 != NULL &&
		                   mpx16[0] < 2000 && mpx16[63 * 4] > 64000,
		           "mirror_h flips RGBA128F 16-bit gradient cleanly");
		free(mpx16);

		check_that(
			kde_svg_render_png(csvg, "mask-center", 64, 16, kpng,
			                   0, NULL) &&
				inspect_png(kpng, &pw, &ph, &bpc, &ct, NULL) &&
				bpc == 8,
			"exact 8-bit opaque mask keeps 8-bit PNG output");
		cs = cairo_image_surface_create_from_png(kpng);
		pixel_argb(cs, 32, 8, &a0, &r0, &g0, &b0);
		check_that(a0 == 255 && r0 == 0 && g0 == 0 && b0 == 0,
		           "8-bit mask preserves exact opaque black pixels");
		cairo_surface_destroy(cs);
		kde_svg_close(csvg);

		snprintf(kd, sizeof(kd), "%s/kd", root);
		write_rel(kd, "kde/plasma/desktoptheme/ta/metadata.desktop",
		          "[Settings]\nFallbackTheme=default\n");
		write_rel(kd, "kde/plasma/desktoptheme/ta/plasmarc",
		          "[Settings]\nFallbackImageSet=tb\n");
		for (y = 0; y < 2; y++) {
			snprintf(cp, sizeof(cp),
			         "<svg xmlns=\"http://www.w3.org/2000/svg\" "
			         "viewBox=\"0 0 10 10\"><rect id=\"center\" "
			         "width=\"10\" height=\"10\" "
			         "fill=\"#%s\"/></svg>",
			         y ? "654321" : "123456");
			write_rel(kd,
			          y ? "kde/plasma/desktoptheme/breeze/solid/"
			              "widgets/panel-background.svg" :
			              "kde/plasma/desktoptheme/tb/widgets/"
			              "panel-background.svg",
			          cp);
		}
		kde_theme_chain("ta", kd, &ch);
		check_that(ch.n >= 3 && strstr(ch.v[0], "/ta") &&
		                   strstr(ch.v[1], "/tb") &&
		                   strstr(ch.v[2], "/breeze"),
		           "FallbackImageSet + default->breeze chain order");
		vfree(&ch);
		lsvg = kde_svg_open_theme_layered(
			"ta", "solid/widgets/panel-background", kd, NULL, NULL,
			NULL);
		check_that(verify_uniform_layer(lsvg, "center", 10, 10, 1,
		                                0x12, 0x34, 0x56),
		           "per-theme solid/->base precedes deeper solid/");
		kde_svg_close(lsvg);

		{
			char dt[PATH_MAX], sd[PATH_MAX], *sc;
			struct kde_svg *dsvg, *fsvg;

			snprintf(dt, sizeof(dt),
			         "%s/kde/plasma/desktoptheme/ta", kd);
			write_rel(kd,
			          "kde/plasma/desktoptheme/ta/widgets/"
			          "panel-background.svg",
			          "<svg xmlns=\"http://www.w3.org/2000/svg\" "
			          "viewBox=\"0 0 10 10\"><rect id=\"center\" "
			          "width=\"10\" height=\"10\" "
			          "fill=\"#abcdef\"/></svg>");
			dsvg = kde_svg_open_theme_layered(
				dt, "widgets/panel-background", kd, NULL, NULL,
				NULL);
			check_that(verify_uniform_layer(dsvg, "center", 10, 10,
			                                1, 0xab, 0xcd, 0xef),
			           "theme directory path opens "
			           "widgets/panel-background");
			kde_svg_close(dsvg);

			fsvg = kde_svg_open_theme_layered(
				dt, "solid/widgets/panel-background", kd, NULL,
				NULL, NULL);
			check_that(verify_uniform_layer(fsvg, "center", 10, 10,
			                                1, 0xab, 0xcd, 0xef),
			           "theme directory path falls back from "
			           "solid/");
			kde_svg_close(fsvg);

			snprintf(sd, sizeof(sd), "%s/DirScheme", data_dir);
			mkdir_p(sd);
			sc = kde_find_color_scheme("DirScheme", data_dir);
			check_that(sc == NULL,
			           "kde_find_color_scheme skips directory "
			           "matching scheme name");
			free(sc);
			write_rel(data_dir, "color-schemes/RegScheme.colors",
			          "[Colors:Window]\n"
			          "BackgroundNormal=1,2,3\n");
			sc = kde_find_color_scheme("RegScheme", data_dir);
			check_that(sc && strstr(sc, "/RegScheme.colors"),
			           "kde_find_color_scheme finds regular "
			           ".colors file");
			free(sc);
		}
	}

	check_section("Icon recoloring dark vs light and GCD concurrency");
	{
		char icon_svg[PATH_MAX], icon_svgz[PATH_MAX];
		char icon_nostyle[PATH_MAX], outs[4][PATH_MAX];
		char err[256] = "", *dcss, *lcss;
		const char *svg_body =
			"<svg xmlns=\"http://www.w3.org/2000/svg\" "
			"viewBox=\"0 0 64 64\">\n"
			"<defs><style id=\"current-color-scheme\" "
			"type=\"text/css\">"
			".ColorScheme-Text{color:#3b3f42;}</style></defs>\n"
			"<rect x=\"4\" y=\"4\" width=\"56\" height=\"56\" "
			"class=\"ColorScheme-Text\" fill=\"currentColor\"/>\n"
			"</svg>\n";
		const struct {
			const char *svg, *name, *rmsg, *pmsg;
			int dark;
		} cases[4] = {
			{ icon_svg, "dark", "renders dark SVG icon",
			  "dark render produces bright foreground pixels", 1 },
			{ icon_svg, "light", "renders light SVG icon",
			  "light render produces dark foreground pixels", 0 },
			{ icon_svgz, "gz", "renders dark .svgz icon",
			  ".svgz render applies dark ColorScheme-Text", 1 },
			{ icon_nostyle, "inj",
			  "injects style into SVG lacking <style> tag",
			  "injected style colors ColorScheme-Text", 1 },
		};
		int par_ok[16], i;
		struct gcd_render_ctx gctx;

		snprintf(icon_svg, sizeof(icon_svg), "%s/icon.svg", root);
		snprintf(icon_svgz, sizeof(icon_svgz), "%s/icon.svgz", root);
		snprintf(icon_nostyle, sizeof(icon_nostyle), "%s/nostyle.svg",
		         root);
		mkd_write_text(icon_svg, svg_body);
		check_that(write_gz(icon_svgz, svg_body),
		           "writes compressed .svgz fixture");
		mkd_write_text(
			icon_nostyle,
			"<svg xmlns=\"http://www.w3.org/2000/svg\" "
			"viewBox=\"0 0 64 64\">\n"
			"<rect x=\"4\" y=\"4\" width=\"56\" height=\"56\" "
			"class=\"ColorScheme-Text\" fill=\"currentColor\"/>\n"
			"</svg>\n");
		dcss = kde_stylesheet(plasma_c, scheme_c, NULL, NULL, NULL);
		lcss = kde_stylesheet(light_c, NULL, NULL, NULL, NULL);
		for (i = 0; i < 4; i++) {
			cairo_surface_t *sf;
			int a, r, g, b;

			snprintf(outs[i], sizeof(outs[i]), "%s/%s.png", root,
			         cases[i].name);
			check_that(kde_svg_render_icon(
					   cases[i].svg,
					   cases[i].dark ? dcss : lcss, 64,
					   outs[i], err, sizeof(err)),
			           cases[i].rmsg);
			sf = cairo_image_surface_create_from_png(outs[i]);
			pixel_argb(sf, 32, 32, &a, &r, &g, &b);
			check_that(a == 255 && (cases[i].dark ?
			                                (r > 240 && g > 240 &&
			                                 b > 240) :
			                                (r < 50 && g < 50 &&
			                                 b < 50)),
			           cases[i].pmsg);
			cairo_surface_destroy(sf);
		}

		memset(par_ok, 0, sizeof(par_ok));
		gctx.svg_path = icon_svg;
		gctx.css = dcss;
		gctx.out_dir = root;
		gctx.ok = par_ok;
		kde_svg_init_threads();
		dispatch_apply_f(
			16,
			dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0),
			&gctx, gcd_worker);
		for (i = 0; i < 16 && par_ok[i]; i++)
			;
		check_that(i == 16, "16 concurrent GCD icon renders succeed");

		free(dcss);
		free(lcss);
	}

	check_section("Aurorae in-process export: 80-file contract, "
	              "fallbacks, svgz and style rejection");
	{
		static const char *const ks[4] = { "close", "minimize",
		                                   "maximize", "restore" };
		static const char *const ss[5] = { "active", "inactive",
		                                   "hover", "pressed",
		                                   "disabled" };
		static const char *const dk[2] = { "", "_dark" };
		static const char *const sc[2] = { "1x", "2x" };
		const char *close_svg_txt =
			"<svg xmlns=\"http://www.w3.org/2000/svg\" "
			"width=\"30\" height=\"20\">"
			"<rect id=\"active-center\" x=\"0\" y=\"0\" "
			"width=\"30\" height=\"20\" fill=\"#ff0000\"/>"
			"<rect id=\"hover-center\" x=\"0\" y=\"0\" "
			"width=\"30\" height=\"20\" fill=\"#00ff00\"/>"
			"<rect id=\"inactive-center\" x=\"0\" y=\"0\" "
			"width=\"30\" height=\"20\" fill=\"#0000ff\"/>"
			"<rect id=\"deactivated-center\" x=\"0\" y=\"0\" "
			"width=\"30\" height=\"20\" fill=\"#808080\"/>"
			"</svg>";
		const char *min_svg_txt =
			"<svg xmlns=\"http://www.w3.org/2000/svg\" "
			"width=\"30\" height=\"20\">"
			"<rect id=\"active-center\" x=\"0\" y=\"0\" "
			"width=\"30\" height=\"20\" fill=\"#ff0000\"/>"
			"</svg>";
		const char *max_svg_txt =
			"<svg xmlns=\"http://www.w3.org/2000/svg\" "
			"width=\"30\" height=\"20\">"
			"<rect id=\"active-center\" x=\"0\" y=\"0\" "
			"width=\"30\" height=\"20\" fill=\"#ff0000\"/>"
			"<rect id=\"pressed-center\" x=\"0\" y=\"0\" "
			"width=\"30\" height=\"20\" fill=\"#ffff00\"/>"
			"</svg>";
		char ath[PATH_MAX], aout[PATH_MAX], csvg[PATH_MAX],
			cgz[PATH_MAX], ccol[PATH_MAX], p1[PATH_MAX];
		char *uncomp = NULL;
		size_t uncomp_len = 0;
		cairo_surface_t *sf;
		int k, s, d, r, count = 0, x, y;
		int top_clear = 1, bot_clear = 1, a, cr, cg, cb;

		snprintf(ath, sizeof(ath), "%s/aur-fixture", root);
		snprintf(aout, sizeof(aout), "%s/aur-out", root);
		snprintf(csvg, sizeof(csvg), "%s/close.svg", ath);
		snprintf(cgz, sizeof(cgz), "%s/close.svgz", ath);
		snprintf(ccol, sizeof(ccol), "%s/aur-test.colors", root);
		write_rel(ath, "aur-fixturerc",
		          "[General]\nButtonWidth=30\nButtonHeight=20\n");
		write_rel(ath, "close.svg", close_svg_txt);
		write_rel(ath, "minimize.svg", min_svg_txt);
		write_rel(ath, "maximize.svg", max_svg_txt);

		check_that(run_aurorae(3, (char *[]){ "aurorae-export", ath,
		                                      aout, NULL }) == 0,
		           "aurorae_main succeeds on disposable theme");
		for (k = 0; k < 4; k++)
			for (s = 0; s < 5; s++)
				for (d = 0; d < 2; d++)
					for (r = 0; r < 2; r++) {
						snprintf(p1, sizeof(p1),
						         "%s/%s_%s%s@%s.png",
						         aout, ks[k], ss[s],
						         dk[d], sc[r]);
						if (mkd_file_exists(p1))
							count++;
					}
		check_that(count == 80,
		           "all 80 Aurorae runtime button files exist");
		check_that(!files_eq_in(aout, "close_hover@2x.png",
		                        "close_active@2x.png"),
		           "theme hover artwork is used");
		check_that(files_eq_in(aout, "close_pressed@2x.png",
		                       "close_hover@2x.png"),
		           "pressed falls back to hover");
		check_that(files_eq_in(aout, "minimize_inactive@2x.png",
		                       "minimize_active@2x.png"),
		           "inactive falls back to active");
		check_that(!files_eq_in(aout, "close_disabled@2x.png",
		                        "close_inactive@2x.png"),
		           "deactivated-center draws disabled");
		check_that(files_eq_in(aout, "restore_pressed@2x.png",
		                       "maximize_pressed@2x.png"),
		           "restore falls back to maximize");
		check_that(files_eq_in(aout, "close_active_dark@1x.png",
		                       "close_active@1x.png"),
		           "dark files repeat the artwork");

		/* 30x20 aspect-fit into 44x44: y in [7.33..36.67], so rows
		 * 0..6 and 37..43 must be completely transparent. */
		snprintf(p1, sizeof(p1), "%s/close_active@2x.png", aout);
		uncomp = test_read_alloc(p1, &uncomp_len);
		sf = cairo_image_surface_create_from_png(p1);
		check_that(cairo_surface_status(sf) == CAIRO_STATUS_SUCCESS &&
		                   cairo_image_surface_get_width(sf) == 44 &&
		                   cairo_image_surface_get_height(sf) == 44,
		           "Aurorae 2x canvas is 44x44");
		for (y = 0; y <= 6; y++)
			for (x = 0; x < 44; x++) {
				pixel_argb(sf, x, y, &a, &cr, &cg, &cb);
				if (a != 0)
					top_clear = 0;
			}
		for (y = 37; y < 44; y++)
			for (x = 0; x < 44; x++) {
				pixel_argb(sf, x, y, &a, &cr, &cg, &cb);
				if (a != 0)
					bot_clear = 0;
			}
		pixel_argb(sf, 22, 22, &a, &cr, &cg, &cb);
		check_that(top_clear && bot_clear && a == 255 && cr > 240 &&
		                   cg < 15 && cb < 15,
		           "aspect-fit centering leaves top/bottom rows clear "
		           "and fills center");
		cairo_surface_destroy(sf);

		/* .svgz identity via write_gz() -> aurorae_main(). */
		check_that(write_gz(cgz, close_svg_txt),
		           "writes Aurorae close.svgz");
		unlink(csvg);
		check_that(run_aurorae(3, (char *[]){ "aurorae-export", ath,
		                                      aout, NULL }) == 0,
		           "svgz Aurorae button export succeeds");
		{
			size_t gz_len = 0;
			char *gz_png = test_read_alloc(p1, &gz_len);

			check_that(uncomp && gz_png && uncomp_len == gz_len &&
			                   memcmp(uncomp, gz_png, gz_len) == 0,
			           "Aurorae .svgz renders identically to "
			           ".svg");
			free(gz_png);
		}
		free(uncomp);
		unlink(cgz);

		/* Unclosed <style id="current-color-scheme"> with colors file
		 * must fail cleanly without hanging. */
		write_rel(ath, "close.svg",
		          "<svg xmlns=\"http://www.w3.org/2000/svg\" "
		          "width=\"30\" height=\"20\">"
		          "<style id=\"current-color-scheme\">"
		          ".ColorScheme-Text{color:#000;}"
		          "<rect id=\"active-center\" width=\"30\" "
		          "height=\"20\"/></svg>");
		mkd_write_text(ccol,
		               "[Colors:Window]\nForegroundNormal=255,0,0\n");
		check_that(run_aurorae(4, (char *[]){ "aurorae-export", ath,
		                                      aout, ccol, NULL }) != 0,
		           "unclosed current-color-scheme style fails cleanly "
		           "without hanging");
		unlink(csvg);
		check_that(run_aurorae(3, (char *[]){ "aurorae-export", ath,
		                                      aout, NULL }) != 0,
		           "theme without a close button fails");
	}

	check_section("kde-core tray colors, gz, qt4 strip, CSS, chain, RGB");
	{
		static const unsigned char corrupt_gz[] = {
			0x1f, 0x8b, 8, 0, 0, 0, 0, 0, 0, 3, 0x73, 1, 0
		};
		static const int vals[7] = { 0, 1, 17, 127, 128, 254, 255 };
		char bad_gz[PATH_MAX], ok_gz[PATH_MAX], kd2[PATH_MAX];
		char hex[16], dec[32];
		struct kde_rgb tx, bg, hi, p;
		struct vec ch = { 0 };
		size_t olen = 0, ri, gi, bi;
		char *res;
		int rt_ok = 1;

		/* kde_resolve_tray_colors precedence. */
		unsetenv("MKD_COLOR_SCHEME");
		unsetenv("MKD_ACCENT_COLOR");
		write_rel(data_dir, "color-schemes/CustomRed.colors",
		          "[Colors:Window]\nForegroundNormal=221,34,51\n"
		          "BackgroundNormal=10,20,30\n"
		          "[Colors:Selection]\nBackgroundNormal=40,50,60\n");
		{
			char *red = pathf("%s/color-schemes/CustomRed.colors",
			                  data_dir);
			kde_resolve_tray_colors(NULL, red, NULL, &tx, &bg,
			                        &hi);
			check_that(tx.r == 221 && tx.g == 34 && tx.b == 51 &&
			                   bg.r == 10 && bg.g == 20 &&
			                   bg.b == 30 && hi.r == 40 &&
			                   hi.g == 50 && hi.b == 60,
			           "kde_resolve_tray_colors reads scheme");
			kde_resolve_tray_colors(plasma_c, red, "#e93d58", &tx,
			                        &bg, &hi);
			check_that(tx.r == 252 && bg.r == 32 && hi.r == 233 &&
			                   hi.g == 61 && hi.b == 88,
			           "plasma overrides scheme and accent sets "
			           "highlight");
			free(red);
		}
		setenv("MKD_COLOR_SCHEME", "CustomRed", 1);
		kde_resolve_tray_colors(NULL, NULL, NULL, &tx, &bg, &hi);
		unsetenv("MKD_COLOR_SCHEME");
		check_that(tx.r == 221 && tx.g == 34 && tx.b == 51,
		           "MKD_COLOR_SCHEME supplies tray colors");

		/* kde_read_gz: valid, cap exceeded, corrupt/truncated. */
		snprintf(ok_gz, sizeof(ok_gz), "%s/ok.svgz", root);
		snprintf(bad_gz, sizeof(bad_gz), "%s/corrupt.svgz", root);
		check_that(write_gz(ok_gz, "<svg>hello</svg>"),
		           "writes valid gz fixture");
		res = kde_read_gz(ok_gz, 1024, &olen);
		check_that(res && olen == 16 &&
		                   !strcmp(res, "<svg>hello</svg>"),
		           "kde_read_gz inflates valid gz");
		free(res);
		res = kde_read_gz(ok_gz, 4, &olen);
		check_that(res == NULL, "kde_read_gz enforces maxb limit");
		test_write_bytes(bad_gz, corrupt_gz, sizeof(corrupt_gz), 0644);
		check_that(kde_read_gz(bad_gz, 1024, &olen) == NULL &&
		                   kde_read_gz(NULL, 1024, &olen) == NULL,
		           "kde_read_gz rejects corrupt/truncated gz");

		/* kde_svg_strip_qt4 removes pattern-filled shapes only. */
		{
			const char *q =
				"<svg><defs><pattern id=\"p1\"/></defs>"
				"<rect fill=\"url(#p1)\"/>"
				"<rect id=\"keep\" fill=\"#123456\"/></svg>";
			res = kde_svg_strip_qt4(q, strlen(q), &olen);
			check_that(
				res && !strstr(res, "url(#p1)") &&
					strstr(res, "id=\"keep\""),
				"kde_svg_strip_qt4 drops qt4 pattern shape");
			free(res);
		}

		/* kde_svg_apply_css: valid, self-closing, missing, unclosed.
		 */
		{
			const char *css = ".ColorScheme-Text{color:#112233;}";
			const char *s_ok =
				"<svg><style id=\"current-color-scheme\">"
				"old</style><rect/></svg>";
			const char *s_sc =
				"<svg><style id='current-color-scheme'/>"
				"<rect/></svg>";
			const char *s_no =
				"<svg><rect "
				"class=\"ColorScheme-Text\"/></svg>";
			const char *s_un =
				"<svg><style id=\"current-color-scheme\">"
				".a{color:#000;}<rect width=\"10\"/></svg>";

			res = kde_svg_apply_css(s_ok, strlen(s_ok), css, 1,
			                        &olen);
			check_that(res && strstr(res, css) &&
			                   !strstr(res, "old"),
			           "kde_svg_apply_css replaces style body");
			free(res);

			res = kde_svg_apply_css(s_sc, strlen(s_sc), css, 1,
			                        &olen);
			check_that(res && strstr(res, css) &&
			                   strstr(res, "</style>"),
			           "kde_svg_apply_css expands self-closing "
			           "style");
			free(res);

			check_that(kde_svg_apply_css(s_no, strlen(s_no), css,
			                             1, &olen) == NULL,
			           "kde_svg_apply_css req=1 rejects missing");
			res = kde_svg_apply_css(s_no, strlen(s_no), css, 0,
			                        &olen);
			check_that(res && strstr(res, css),
			           "kde_svg_apply_css req=0 injects style");
			free(res);

			check_that(kde_svg_apply_css(s_un, strlen(s_un), css,
			                             0, &olen) == NULL &&
			                   kde_svg_apply_css(s_un,
			                                     strlen(s_un), css,
			                                     1, &olen) == NULL,
			           "kde_svg_apply_css rejects unclosed style "
			           "without hanging");
		}

		/* kde_theme_chain comma-separated X-Plasma-FallbackTheme. */
		snprintf(kd2, sizeof(kd2), "%s/kd-comma", root);
		write_rel(kd2,
		          "kde/plasma/desktoptheme/comma-child/metadata.json",
		          "{\"KPlugin\":{\"Id\":\"comma-child\"},"
		          "\"X-Plasma-FallbackTheme\":\"no-such, breeze\"}");
		write_rel(kd2, "kde/plasma/desktoptheme/comma-child/plasmarc",
		          "[BlurBehindEffect]\nenabled=true\n");
		write_rel(kd2, "kde/plasma/desktoptheme/breeze/colors",
		          "[Colors:Window]\nBackgroundNormal=1,2,3\n");
		kde_theme_chain("comma-child", kd2, &ch);
		check_that(ch.n >= 2 && strstr(ch.v[0], "/comma-child") &&
		                   strstr(ch.v[1], "/breeze"),
		           "kde_theme_chain resolves comma FallbackTheme");
		vfree(&ch);

		/* kde_parse_color hex & decimal round-trip (7^3 = 343). */
		for (ri = 0; ri < 7; ri++)
			for (gi = 0; gi < 7; gi++)
				for (bi = 0; bi < 7; bi++) {
					snprintf(hex, sizeof(hex),
					         "#%02x%02x%02x", vals[ri],
					         vals[gi], vals[bi]);
					if (!kde_parse_color(hex, &p) ||
					    p.r != vals[ri] ||
					    p.g != vals[gi] || p.b != vals[bi])
						rt_ok = 0;
					snprintf(dec, sizeof(dec), "%d,%d,%d",
					         vals[ri], vals[gi], vals[bi]);
					if (!kde_parse_color(dec, &p) ||
					    p.r != vals[ri] ||
					    p.g != vals[gi] || p.b != vals[bi])
						rt_ok = 0;
				}
		check_that(rt_ok,
		           "kde_parse_color 343-point hex/decimal round-trip");
	}

	mkd_remove_tree(root, 0);
	return check_finish("KDE SVG");
}