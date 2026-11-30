#include <cairo.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../kde-svg.h"
#include "../util.h"

char *argv0 = "tasks-export";

static int
fuzzy_compare(double a, double b)
{
	double m = fabs(a) < fabs(b) ? fabs(a) : fabs(b);
	return fabs(a - b) * 1e12 <= m;
}

static void
uniform_axis(double *pos, double *len, double opos, double olen, double dpos,
             double dlen)
{
	double scale = dlen / olen, pscale = dpos / opos;
	double to = dpos - floor(dpos), from = opos - floor(opos), a, b,
	       off = 0.0;
	if (fabs(pscale) <= 1e-12 || fuzzy_compare(scale, pscale))
		return;
	if (!fuzzy_compare(to, from)) {
		a = to - from;
		b = (to > from) ? a - 1.0 : a + 1.0;
		off = fabs(a) > fabs(b) ? b : a;
	}
	*pos += off + off * scale;
	*len += off;
}

static struct kde_rect
make_uniform(struct kde_rect orig, struct kde_rect dst)
{
	struct kde_rect res = dst;
	if (fabs(orig.x) <= 1e-12 || fabs(orig.y) <= 1e-12)
		return dst;
	uniform_axis(&res.x, &res.w, orig.x, orig.w, dst.x, dst.w);
	uniform_axis(&res.y, &res.h, orig.y, orig.h, dst.y, dst.h);
	return res;
}

static void
paint_sub_surface(const struct kde_svg *svg, cairo_t *p, const char *id,
                  int sw, int sh, struct kde_rect dst, int uniform, int tiled)
{
	cairo_surface_t *img;
	cairo_t *rcr;
	struct kde_rect orig = { 0 },
			target = { 0, 0, (double)sw, (double)sh };
	if (sw < 1 || sh < 1)
		return;
	img = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, sw, sh);
	if (cairo_surface_status(img) != CAIRO_STATUS_SUCCESS) {
		cairo_surface_destroy(img);
		return;
	}
	rcr = cairo_create(img);
	if (uniform) {
		kde_svg_bounds(svg, id, &orig);
		target = make_uniform(orig, target);
	}
	kde_svg_paint(svg, rcr, id, target);
	cairo_destroy(rcr);
	cairo_save(p);
	cairo_rectangle(p, dst.x, dst.y, dst.w, dst.h);
	cairo_clip(p);
	cairo_translate(p, dst.x, dst.y);
	if (!tiled)
		cairo_scale(p, dst.w / (double)sw, dst.h / (double)sh);
	cairo_set_source_surface(p, img, 0.0, 0.0);
	if (!tiled)
		cairo_pattern_set_filter(cairo_get_source(p),
		                         CAIRO_FILTER_BILINEAR);
	cairo_pattern_set_extend(cairo_get_source(p),
	                         tiled ? CAIRO_EXTEND_REPEAT :
	                                 CAIRO_EXTEND_PAD);
	cairo_set_operator(p, CAIRO_OPERATOR_SOURCE);
	cairo_paint(p);
	cairo_restore(p);
	cairo_surface_destroy(img);
}

static void
svg_paint_piece(const struct kde_svg *svg, cairo_t *p, struct kde_rect r,
                const char *id)
{
	paint_sub_surface(svg, p, id, (int)lround(r.w), (int)lround(r.h), r, 1,
	                  0);
}

static struct kde_rect
snap_rect(struct kde_rect rc)
{
	struct kde_rect out = { (double)lround(rc.x), (double)lround(rc.y),
	                        ceil(rc.w), ceil(rc.h) };
	return out;
}

static struct kde_rect
frame_section(int part, struct kde_rect c, double fw, double fh)
{
	static const int rc[8][2] = { { 0, 1 }, { 2, 1 }, { 1, 0 }, { 1, 2 },
	                              { 0, 0 }, { 2, 0 }, { 0, 2 }, { 2, 2 } };
	double xs[3] = { 0.0, c.x, c.x + c.w },
	       ws[3] = { c.x, c.w, fw - (c.x + c.w) };
	double ys[3] = { 0.0, c.y, c.y + c.h },
	       hs[3] = { c.y, c.h, fh - (c.y + c.h) };
	struct kde_rect r = { xs[rc[part][0]], ys[rc[part][1]],
	                      ws[rc[part][0]], hs[rc[part][1]] };
	return r;
}

static int
render_frame_image(const struct kde_svg *svg, const char *prefix, double w,
                   double h, double scale, const char *out_path)
{
	static const char *const parts[8] = { "left",       "right",
	                                      "top",        "bottom",
	                                      "topleft",    "topright",
	                                      "bottomleft", "bottomright" };
	char id[128];
	double nw[4] = { 0 }, nh[4] = { 0 }, full_w = w * scale,
	       full_h = h * scale;
	int out_w = (int)ceil(full_w), out_h = (int)ceil(full_h), stretch, i;
	cairo_surface_t *out;
	cairo_t *p;
	struct kde_rect c, r;
	cairo_status_t st;

	for (i = 0; i < 4; i++) {
		snprintf(id, sizeof(id), "%s-%s", prefix, parts[i]);
		if (kde_svg_has(svg, id) && kde_svg_bounds(svg, id, &r)) {
			nw[i] = r.w;
			nh[i] = r.h;
		}
	}
	out = cairo_image_surface_create(CAIRO_FORMAT_ARGB32,
	                                 out_w > 1 ? out_w : 1,
	                                 out_h > 1 ? out_h : 1);
	if (cairo_surface_status(out) != CAIRO_STATUS_SUCCESS) {
		cairo_surface_destroy(out);
		return 0;
	}
	p = cairo_create(out);
	cairo_set_operator(p, CAIRO_OPERATOR_SOURCE);
	c.x = nw[0] * scale;
	c.y = nh[2] * scale;
	c.w = full_w - (nw[0] + nw[1]) * scale;
	c.h = full_h - (nh[2] + nh[3]) * scale;
	if (c.w > 0.0 && c.h > 0.0) {
		snprintf(id, sizeof(id), "%s-center", prefix);
		svg_paint_piece(svg, p, c, id);
	}
	for (i = 4; i < 8; i++) {
		snprintf(id, sizeof(id), "%s-%s", prefix, parts[i]);
		if (kde_svg_has(svg, id))
			svg_paint_piece(
				svg, p,
				snap_rect(frame_section(i, c, full_w, full_h)),
				id);
	}
	snprintf(id, sizeof(id), "%s-hint-stretch-borders", prefix);
	stretch = kde_svg_has(svg, "hint-stretch-borders") ||
	          kde_svg_has(svg, id);
	for (i = 0; i < 4; i++) {
		struct kde_rect rc = frame_section(i, c, full_w, full_h);
		snprintf(id, sizeof(id), "%s-%s", prefix, parts[i]);
		if (!kde_svg_has(svg, id) || rc.w <= 0.0 || rc.h <= 0.0)
			continue;
		if (stretch)
			svg_paint_piece(svg, p, rc, id);
		else {
			int gw = (int)ceil(nw[i] * scale),
			    gh = (int)ceil(nh[i] * scale);
			paint_sub_surface(svg, p, id, gw > 1 ? gw : 1,
			                  gh > 1 ? gh : 1, snap_rect(rc), 0,
			                  1);
		}
	}
	cairo_destroy(p);
	st = cairo_surface_write_to_png(out, out_path);
	cairo_surface_destroy(out);
	return st == CAIRO_STATUS_SUCCESS;
}

static void
export_tasks(const struct kde_svg *svg, const char *outdir, int frames_mode,
             int from, int to)
{
	static const char *const edges[3] = { "", "north-", "south-" };
	static const char *const states[10] = {
		"normal",         "focus",       "minimized",
		"hover",          "attention",   "launcher-hover",
		"normal-hover",   "focus-hover", "minimized-hover",
		"attention-hover"
	};
	static const char *const positions[9] = {
		"center",  "top",      "bottom",     "left",       "right",
		"topleft", "topright", "bottomleft", "bottomright"
	};
	int i, j, k, h, scale, count = 0, nstates = frames_mode ? 5 : 10;
	char *dir =
		frames_mode ? pathf("%s/frames", outdir) : copy_string(outdir);
	FILE *fp = NULL;

	mkdir_p(dir);
	free(dir);
	if (!frames_mode) {
		char *manifest = pathf("%s/pieces.tsv", outdir);
		if (!(fp = fopen(manifest, "w")))
			die("fopen %s:", manifest);
		free(manifest);
	}
	for (i = 0; i < 3; i++) {
		for (j = 0; j < nstates; j++) {
			char prefix[64], probe[96], pfx[64];
			snprintf(prefix, sizeof(prefix), "%s%s", edges[i],
			         states[j]);
			snprintf(probe, sizeof(probe), "%s-center", prefix);
			if (!kde_svg_has(svg, probe))
				continue;
			snprintf(probe, sizeof(probe),
			         "%s-hint-compose-over-border", prefix);
			if (kde_svg_has(svg, probe))
				die("unsupported %s", probe);
			if (frames_mode) {
				double lw, rw;
				snprintf(pfx, sizeof(pfx), "%snormal-",
				         edges[i]);
				lw = kde_svg_hint(svg, pfx, "left", "margin",
				                  0, 0.0);
				rw = kde_svg_hint(svg, pfx, "right", "margin",
				                  0, 0.0);
				for (h = from; h <= to; h++) {
					for (scale = 1; scale <= 2; scale++) {
						double w = (double)h + lw + rw;
						char *png = pathf(
							"%s/frames/"
							"%s-%gx%d@%d.png",
							outdir, prefix, w, h,
							scale);
						if (!render_frame_image(
							    svg, prefix, w,
							    (double)h,
							    (double)scale,
							    png))
							die("cannot render %s",
							    png);
						free(png);
						count++;
					}
				}
				continue;
			}
			snprintf(probe, sizeof(probe), "%s-hint-tile-center",
			         prefix);
			if (kde_svg_has(svg, probe))
				die("unsupported %s", probe);
			fprintf(fp, "frame\t%s\t0\n", prefix);
			for (k = 0; k < 9; k++) {
				char id[96];
				snprintf(id, sizeof(id), "%s-%s", prefix,
				         positions[k]);
				kde_svg_export_piece(svg, fp, outdir, id, id,
				                     0, 0, 0);
			}
			snprintf(pfx, sizeof(pfx), "%s-", prefix);
			kde_svg_write_hints(fp, svg, "margins", prefix, pfx,
			                    "margin", 0.0);
		}
	}
	if (frames_mode)
		printf("Rendered %d exact KSvg task frames.\n", count);
	else {
		if (ferror(fp) || fclose(fp) != 0)
			die("write pieces.tsv:");
		puts("Exported horizontal task frames and fixed margins.");
	}
}

int
main(int argc, char **argv)
{
	int frames_mode = 0, i, min_pos, max_pos, npos = 0;
	const char *data_override = NULL, *colors = NULL;
	const char *scheme_colors = NULL, *accent = NULL, *pos[5];
	struct kde_rgb rgb;
	struct kde_svg *svg;

	for (i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "--frames"))
			frames_mode = 1;
		else if (!strcmp(argv[i], "--data-dir") && i + 1 < argc)
			data_override = argv[++i];
		else if (!strcmp(argv[i], "--colors") && i + 1 < argc)
			colors = argv[++i];
		else if (!strcmp(argv[i], "--scheme-colors") && i + 1 < argc)
			scheme_colors = argv[++i];
		else if (!strcmp(argv[i], "--accent") && i + 1 < argc)
			accent = argv[++i];
		else if (npos < 5)
			pos[npos++] = argv[i];
		else
			npos++;
	}
	min_pos = frames_mode ? 4 : 2;
	max_pos = frames_mode ? 5 : 3;
	if (npos < min_pos || npos > max_pos) {
		fputs(frames_mode ?
		              "usage: tasks-export --frames [--data-dir DIR] "
		              "[--colors FILE] [--scheme-colors FILE] "
		              "[--accent COLOR] SVG|THEME OUTPUT HMIN HMAX "
		              "[COLORS]\n" :
		              "usage: tasks-export [--data-dir DIR] "
		              "[--colors FILE] [--scheme-colors FILE] "
		              "[--accent COLOR] SVG|THEME OUTPUT_DIRECTORY "
		              "[COLORS]\n",
		      stderr);
		return 2;
	}
	if (accent && *accent && !kde_svg_parse_color(accent, &rgb))
		die("invalid accent color: %s", accent);
	if ((!colors || !*colors) && npos == max_pos)
		colors = pos[max_pos - 1];
	svg = kde_svg_open_theme_layered(pos[0], "widgets/tasks",
	                                 data_override, colors, scheme_colors,
	                                 accent, 1);
	if (kde_svg_has(svg, "hint-tile-center"))
		die("unsupported hint-tile-center");
	export_tasks(svg, pos[1], frames_mode, frames_mode ? atoi(pos[2]) : 0,
	             frames_mode ? atoi(pos[3]) : 0);
	kde_svg_close(svg);
	return 0;
}
