/* Unit and pixel-level tests for src/kde-svg.c. */
#define _DARWIN_C_SOURCE
#include <cairo.h>
#include <dispatch/dispatch.h>
#include <limits.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>

#include "../src/kde-svg.h"
#include "../src/util.h"
#include "check.h"

char *argv0 = "kde-svg-test";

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

static const char *
first_readable(const char *const *cands, int n)
{
	int i;

	for (i = 0; i < n; i++)
		if (cands[i] && !access(cands[i], R_OK))
			return cands[i];
	return NULL;
}

static void
write_rel(const char *dir, const char *rel, const char *txt)
{
	char *p = pathf("%s/%s", dir, rel), *s = copy_string(p), *sl;

	if ((sl = strrchr(s, '/')) && sl != s) {
		*sl = '\0';
		mkdir_p(s);
	}
	mak4_write_text(p, txt);
	free(s);
	free(p);
}

static void
pixel_argb(cairo_surface_t *surf, int x, int y, int *a, int *r, int *g, int *b)
{
	int stride = cairo_image_surface_get_stride(surf);
	unsigned char *data = cairo_image_surface_get_data(surf);
	uint32_t px;

	cairo_surface_flush(surf);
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

	unsetenv("MAK4_COLOR_SCHEME");
	unsetenv("MAK4_ACCENT_COLOR");
	if (!base_tmp || !*base_tmp)
		base_tmp = "/tmp";
	snprintf(tmpl, sizeof(tmpl), "%s/mak4-kde-svg-XXXXXX", base_tmp);
	if (!(root = mkdtemp(tmpl)))
		die("mkdtemp:");
	snprintf(data_dir, sizeof(data_dir), "%s/data", root);
	snprintf(plasma_c, sizeof(plasma_c), "%s/plasma-dark.colors", root);
	snprintf(scheme_c, sizeof(scheme_c), "%s/BreezeDark.colors", root);
	snprintf(light_c, sizeof(light_c), "%s/plasma-light.colors", root);
	snprintf(env_c, sizeof(env_c), "%s/color-schemes/EnvScheme.colors",
	         data_dir);
	setenv("MAK4_DATA_DIR", data_dir, 1);

	mak4_write_text(plasma_c, "[Colors:Window]\n"
	                          "BackgroundNormal=32,35,38\n"
	                          "ForegroundNormal=252,252,252\n"
	                          "[Colors:Button]\n"
	                          "BackgroundNormal=41,44,48\n"
	                          "ForegroundNormal=252,252,252\n"
	                          "[Colors:Selection]\n"
	                          "ForegroundNormal=252,252,252\n");
	mak4_write_text(scheme_c, "[Colors:Button]\n"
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
	mak4_write_text(light_c, "[Colors:Window]\n"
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
			kde_svg_stylesheet_layered(plasma_c, scheme_c, NULL);
		char *def_css = kde_svg_stylesheet_layered(NULL, NULL, NULL);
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

		setenv("MAK4_COLOR_SCHEME", "EnvScheme", 1);
		env_css = kde_svg_stylesheet_layered(plasma_c, NULL, NULL);
		unsetenv("MAK4_COLOR_SCHEME");
		check_that(strstr(env_css,
		                  ".ColorScheme-Focus{color:#11bb66;}") !=
		                           NULL &&
		                   strstr(env_css,
		                          ".ColorScheme-Background{color:"
		                          "#202326;}") != NULL,
		           "MAK4_COLOR_SCHEME supplies missing focus under "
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

		check_that(kde_svg_parse_color("#e93d58", &rgb) &&
		                   rgb.r == 233 && rgb.g == 61 && rgb.b == 88,
		           "parses #RRGGBB");
		check_that(kde_svg_parse_color("e93d58", &rgb) &&
		                   rgb.r == 233 && rgb.g == 61 && rgb.b == 88,
		           "parses bare RRGGBB");
		check_that(kde_svg_parse_color(" 233 , 61 , 88 ", &rgb) &&
		                   rgb.r == 233 && rgb.g == 61 && rgb.b == 88,
		           "parses R,G,B");
		check_that(kde_svg_parse_color("255, 255, 255, 252", &rgb) &&
		                   rgb.r == 255 && rgb.g == 255 &&
		                   rgb.b == 255,
		           "parses R,G,B,A");
		check_that(!kde_svg_parse_color("", &rgb) &&
		                   !kde_svg_parse_color("#12345", &rgb) &&
		                   !kde_svg_parse_color("#gggggg", &rgb) &&
		                   !kde_svg_parse_color("256,0,0", &rgb) &&
		                   !kde_svg_parse_color("1,2", &rgb) &&
		                   !kde_svg_parse_color("1,2,3,256", &rgb) &&
		                   !kde_svg_parse_color("1,2,3,4,5", &rgb) &&
		                   !kde_svg_parse_color("1,2,3x", &rgb),
		           "rejects malformed color strings");

		c1 = kde_svg_stylesheet_layered(plasma_c, scheme_c, "#e93d58");
		c2 = kde_svg_stylesheet_layered(plasma_c, scheme_c, "e93d58");
		c3 = kde_svg_stylesheet_layered(plasma_c, scheme_c,
		                                "233,61,88");
		setenv("MAK4_ACCENT_COLOR", "#e93d58", 1);
		c4 = kde_svg_stylesheet_layered(plasma_c, scheme_c, NULL);
		unsetenv("MAK4_ACCENT_COLOR");

		check_that(strcmp(c1, c2) == 0 && strcmp(c1, c3) == 0 &&
		                   strcmp(c1, c4) == 0,
		           "#RRGGBB, RRGGBB, R,G,B, and MAK4_ACCENT_COLOR "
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
		mak4_write_text(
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
		css = kde_svg_stylesheet_layered(plasma_c, scheme_c, NULL);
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

	check_section("Cropped stretch, Bayer dither and theme fallback");
	{
		char cp[PATH_MAX], cpng[PATH_MAX], kd[PATH_MAX];
		struct kde_svg *csvg, *lsvg;
		cairo_surface_t *cs;
		struct vec ch = { 0 };
		int y, run = 0, max_run = 0, a0, r0, g0, b0, a1, r1, g1, b1;
		int prev_r = -1;

		snprintf(cp, sizeof(cp), "%s/crop.svg", root);
		snprintf(cpng, sizeof(cpng), "%s/crop.png", root);
		mak4_write_text(
			cp,
			"<svg xmlns=\"http://www.w3.org/2000/svg\" "
			"width=\"100\" height=\"40\" viewBox=\"0 0 100 40\">"
			"<defs><linearGradient id=\"g\" x1=\"0\" y1=\"0\" "
			"x2=\"0\" y2=\"1\"><stop offset=\"0\" "
			"stop-color=\"#fff\" stop-opacity=\"0.7\"/>"
			"<stop offset=\"1\" stop-color=\"#000\" "
			"stop-opacity=\"0.7\"/></linearGradient></defs>"
			"<rect x=\"0\" y=\"0\" width=\"18\" height=\"40\" "
			"fill=\"#ff0000\"/>"
			"<rect id=\"north-center\" x=\"18.25\" y=\"5.5\" "
			"width=\"5\" height=\"7\" fill=\"url(#g)\"/></svg>");
		csvg = kde_svg_open_css(cp, NULL);
		check_that(csvg && kde_svg_render_png(csvg, "north-center",
		                                      2048, 256, cpng, 0,
		                                      NULL),
		           "renders 2048x256 cropped gradient piece");
		cs = cairo_image_surface_create_from_png(cpng);
		pixel_argb(cs, 0, 0, &a0, &r0, &g0, &b0);
		pixel_argb(cs, 0, 255, &a1, &r1, &g1, &b1);
		for (y = 0; y < 256; y++) {
			int a, r, g, b;

			pixel_argb(cs, 1024, y, &a, &r, &g, &b);
			run = (r == prev_r) ? run + 1 : 1;
			if (run > max_run)
				max_run = run;
			prev_r = r;
		}
		check_that(a0 >= 175 && a0 <= 185 && abs(r0 - b0) <= 1 &&
		                   r0 > 165 && r1 < 15 && max_run < 48,
		           "2048x256 cropped render has zero halo and Bayer "
		           "dithering");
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
		kde_svg_theme_chain("ta", kd, &ch);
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
		mak4_write_text(icon_svg, svg_body);
		check_that(write_gz(icon_svgz, svg_body),
		           "writes compressed .svgz fixture");
		mak4_write_text(
			icon_nostyle,
			"<svg xmlns=\"http://www.w3.org/2000/svg\" "
			"viewBox=\"0 0 64 64\">\n"
			"<rect x=\"4\" y=\"4\" width=\"56\" height=\"56\" "
			"class=\"ColorScheme-Text\" fill=\"currentColor\"/>\n"
			"</svg>\n");
		dcss = kde_svg_stylesheet_layered(plasma_c, scheme_c, NULL);
		lcss = kde_svg_stylesheet_layered(light_c, NULL, NULL);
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

	{
		static const char *const tasks_cands[2] = {
			"vendor/libplasma/src/desktoptheme/breeze/widgets/"
			"tasks.svg",
			"/Users/a1/Documents/Source/mak4/vendor/libplasma/src/"
			"desktoptheme/breeze/widgets/tasks.svg"
		};
		static const char *const dark_cands[2] = {
			"vendor/libplasma/src/desktoptheme/breeze-dark/colors",
			"/Users/a1/Documents/Source/mak4/vendor/libplasma/src/"
			"desktoptheme/breeze-dark/colors"
		};
		static const char *const scheme_cands[1] = {
			"/Users/a1/.local/share/mak4/kde/color-schemes/"
			"BreezeDark.colors"
		};
		static const char *const start_cands[2] = {
			"vendor/breeze-icons-src/icons/places/64/"
			"start-here-kde.svg",
			"/Users/a1/Documents/Source/mak4/vendor/"
			"breeze-icons-src/icons/places/64/start-here-kde.svg"
		};
		const char *real_tasks = first_readable(tasks_cands, 2);
		const char *real_dark = first_readable(dark_cands, 2);
		const char *real_scheme = first_readable(scheme_cands, 1);
		const char *real_start = first_readable(start_cands, 2);

		if (real_tasks && real_dark && real_scheme && real_start) {
			struct kde_svg *tsvg, *asvg;
			char *dcss, *lcss, d_png[PATH_MAX], l_png[PATH_MAX];
			char err[256] = "";
			cairo_surface_t *sd, *sl;
			int a, r, g, b;

			check_section("Bonus real Breeze Dark verification");
			tsvg = kde_svg_open_theme_layered(
				real_tasks, "widgets/tasks", NULL, real_dark,
				real_scheme, NULL);
			check_that(verify_uniform_layer(
					   tsvg, "north-focus-center", 72, 60,
					   1, 61, 174, 233),
			           "real tasks.svg #north-focus-center 72x60 "
			           "uniform #3daee9");
			check_that(verify_uniform_layer(
					   tsvg, "north-normal-center", 72, 60,
					   1, 252, 252, 252),
			           "real tasks.svg #north-normal-center 72x60 "
			           "uniform #fcfcfc");
			kde_svg_close(tsvg);

			asvg = kde_svg_open_theme_layered(
				real_tasks, "widgets/tasks", NULL, real_dark,
				real_scheme, "#e93d58");
			check_that(verify_uniform_layer(
					   asvg, "north-focus-center", 72, 60,
					   1, 233, 61, 88),
			           "real tasks.svg #north-focus-center with "
			           "accent #e93d58");
			kde_svg_close(asvg);

			dcss = kde_svg_stylesheet_layered(real_dark,
			                                  real_scheme, NULL);
			lcss = kde_svg_stylesheet_layered(NULL, NULL, NULL);
			snprintf(d_png, sizeof(d_png), "%s/start-dark.png",
			         root);
			snprintf(l_png, sizeof(l_png), "%s/start-light.png",
			         root);
			check_that(kde_svg_render_icon(real_start, dcss, 64,
			                               d_png, err,
			                               sizeof(err)),
			           "renders real start-here-kde.svg under "
			           "Breeze Dark");
			check_that(kde_svg_render_icon(real_start, lcss, 64,
			                               l_png, err,
			                               sizeof(err)),
			           "renders real start-here-kde.svg under "
			           "Breeze Light");

			sd = cairo_image_surface_create_from_png(d_png);
			pixel_argb(sd, 50, 22, &a, &r, &g, &b);
			check_that(a == 255 && r > 240 && g > 240 && b > 240,
			           "real start-here-kde K is bright on Breeze "
			           "Dark");
			pixel_argb(sd, 19, 9, &a, &r, &g, &b);
			check_that(a == 255 && r > 240 && g > 120 && g < 155 &&
			                   b > 85 && b < 120,
			           "real start-here-kde coral dot keeps "
			           "#fa8865");
			cairo_surface_destroy(sd);

			sl = cairo_image_surface_create_from_png(l_png);
			pixel_argb(sl, 50, 22, &a, &r, &g, &b);
			check_that(a == 255 && r < 50 && g < 50 && b < 50,
			           "real start-here-kde K is dark on Breeze "
			           "Light");
			cairo_surface_destroy(sl);

			free(dcss);
			free(lcss);
		}
	}

	mak4_remove_tree(root, 0);
	return check_finish("KDE SVG");
}