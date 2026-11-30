#include <CoreGraphics/CoreGraphics.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/dock/frame.h"
#include "../src/image.h"
#include "check.h"

static void
check_shadow_edges(const char *dir)
{
	static const struct {
		const char *name;
		int horiz;
	} edges[4] = {
		{ "shadow-top", 1 },
		{ "shadow-bottom", 1 },
		{ "shadow-left", 0 },
		{ "shadow-right", 0 },
	};
	char err[512] = "";
	struct mak4_frame_assets *assets =
		mak4_frame_assets_open_side(dir, "shadow", err, sizeof(err));
	int i;

	if (!assets) {
		check_that(0, dir);
		return;
	}
	for (i = 0; i < 4; i++) {
		const struct mak4_frame_piece *piece =
			mak4_frame_assets_find(assets, edges[i].name);
		unsigned char *px, best_max = 0, a0, am, a1;
		size_t w = 0, h = 0, best = 0, x, y;
		char msg[1200];

		if (!piece || !piece->image)
			continue;
		px = mak4_image_pixels(piece->image, &w, &h);
		if (!px || !w || !h) {
			free(px);
			snprintf(msg, sizeof(msg), "%s: %s has pixels", dir,
			         edges[i].name);
			check_that(0, msg);
			continue;
		}
		for (y = 0; y < h; y++)
			for (x = 0; x < w; x++) {
				unsigned char a = px[(y * w + x) * 4 + 3];

				if (a > best_max) {
					best_max = a;
					best = edges[i].horiz ? y : x;
				}
			}
		if (edges[i].horiz) {
			a0 = px[(best * w) * 4 + 3];
			am = px[(best * w + w / 2) * 4 + 3];
			a1 = px[(best * w + w - 1) * 4 + 3];
		} else {
			a0 = px[best * 4 + 3];
			am = px[((h / 2) * w + best) * 4 + 3];
			a1 = px[((h - 1) * w + best) * 4 + 3];
		}
		snprintf(msg, sizeof(msg), "%s: %s spans full %s", dir,
		         edges[i].name, edges[i].horiz ? "width" : "height");
		check_that(a0 > 0 && am > 0 && a1 > 0, msg);
		free(px);
	}
	mak4_frame_assets_close(assets);
}

static void
check_piece_uniform_alpha(const char *dir, const struct mak4_frame_piece *p)
{
	unsigned char *px, ca;
	size_t w = 0, h = 0;
	int ok;
	char msg[1200];

	if (!p || !p->image)
		return;
	px = mak4_image_pixels(p->image, &w, &h);
	if (!px || !w || !h) {
		free(px);
		snprintf(msg, sizeof(msg), "%s: %s has pixels", dir, p->name);
		check_that(0, msg);
		return;
	}
	ca = px[((h / 2) * w + w / 2) * 4 + 3];
	ok = ca > 0 && px[3] == ca && px[(w - 1) * 4 + 3] == ca &&
	     px[((h - 1) * w) * 4 + 3] == ca &&
	     px[((h - 1) * w + w - 1) * 4 + 3] == ca;
	snprintf(msg, sizeof(msg), "%s: %s has uniform corner alpha (no seam)",
	         dir, p->name);
	check_that(ok, msg);
	free(px);
}

int
main(int argc, char **argv)
{
	int i;

	check_section("Breeze panel frames");
	for (i = 1; i < argc; i++) {
		char dir[1024], err[512] = "", msg[1200];
		const char *eq = strchr(argv[i], '=');
		int want[3];
		struct mak4_frame_assets *assets;
		const struct mak4_frame_piece *center;
		struct mak4_frame_margins m = { 0 }, ins = { 0 };
		CGImageRef image;
		unsigned char *px;
		size_t w = 0, h = 0, c, x, y;
		int covered = 1, colour, k;
		double a;

		if (!eq || (size_t)(eq - argv[i]) >= sizeof(dir) ||
		    sscanf(eq + 1, "%d,%d,%d", &want[0], &want[1], &want[2]) !=
		            3) {
			fprintf(stderr, "usage: theme-frames-test "
			                "DIR=R,G,B...\n");
			return 2;
		}
		memcpy(dir, argv[i], (size_t)(eq - argv[i]));
		dir[eq - argv[i]] = '\0';

		assets = mak4_frame_assets_open_side(dir, "north", err,
		                                     sizeof(err));
		if (!assets) {
			fprintf(stderr, "%s: %s\n", dir, err);
			return 1;
		}
		center = mak4_frame_assets_find(assets, "north-center");
		snprintf(msg, sizeof(msg),
		         "%s: the centre is a tile (hint-tile-center)", dir);
		check_that(center && (center->tile || center->solid), msg);
		check_piece_uniform_alpha(dir, center);

		snprintf(msg, sizeof(msg),
		         "%s: Breeze does not compose over its borders", dir);
		check_that(!mak4_frame_assets_composed(assets, "north"), msg);

		snprintf(msg, sizeof(msg),
		         "%s: FrameSvg margins from hint-SIDE-margin", dir);
		check_that(mak4_frame_assets_margins(assets, "north", &m) &&
		                   m.left == 4 && m.top == 4 && m.right == 4 &&
		                   m.bottom == 4,
		           msg);

		snprintf(msg, sizeof(msg), "%s: insets from hint-SIDE-inset",
		         dir);
		check_that(mak4_frame_assets_insets(assets, "north", &ins) &&
		                   ins.left >= 0,
		           msg);

		image = mak4_frame_assets_render_frame(assets, "north", 803,
		                                       48, 2, MAK4_BORDER_ALL,
		                                       err, sizeof(err));
		px = mak4_image_pixels(image, &w, &h);
		for (y = 10; y < h - 10; y++)
			for (x = 10; x < w - 10; x++)
				covered &= (px[(y * w + x) * 4 + 3] != 0);
		snprintf(msg, sizeof(msg),
		         "%s: the tiled centre covers the whole frame", dir);
		check_that(covered, msg);

		c = ((h / 2) * w + w / 2) * 4;
		a = px[c + 3] / 255.0;
		colour = a > 0;
		for (k = 0; k < 3; k++)
			colour &= fabs(px[c + k] / a - want[k]) <= 2.0;
		snprintf(msg, sizeof(msg),
		         "%s: the centre has the theme's Window background",
		         dir);
		check_that(colour, msg);

		free(px);
		CGImageRelease(image);
		mak4_frame_assets_close(assets);
		check_shadow_edges(dir);
	}

	check_section("Shadow edge tiles");
	{
		static const char *const dirs[2] = {
			"assets/panel",
			"assets/panel/solid",
		};
		int j;

		for (j = 0; j < 2; j++) {
			char tsv[256];
			FILE *f;

			snprintf(tsv, sizeof(tsv), "%s/pieces.tsv", dirs[j]);
			if (!(f = fopen(tsv, "r")))
				continue;
			fclose(f);
			check_shadow_edges(dirs[j]);
		}
	}

	check_section("Tiling (QPainter::drawTiledPixmap)");
	{
		const double scale = 2.0, height = 20.0;
		CGContextRef tile_ctx = mak4_frame_context(6, 4);
		struct mak4_frame_piece piece = { 0 };
		CGContextRef c;
		CGImageRef out;
		unsigned char *px;
		size_t ow = 0, oh = 0;
		double x;
		int phase = 1;

		CGContextSetRGBFillColor(tile_ctx, 0, 0, 1, 1);
		CGContextFillRect(tile_ctx, CGRectMake(0, 0, 6, 4));
		CGContextSetRGBFillColor(tile_ctx, 1, 0, 0, 1);
		CGContextFillRect(tile_ctx, CGRectMake(0, 0, 2, 4));
		piece.image = CGBitmapContextCreateImage(tile_ctx);
		piece.w = 3;
		piece.h = 2;
		piece.tile = 1;
		CGContextRelease(tile_ctx);

		c = mak4_frame_context(40, 40);
		mak4_frame_draw_piece(c, &piece, CGRectMake(5, 4, 13, 7),
		                      height, scale);
		out = CGBitmapContextCreateImage(c);
		CGContextRelease(c);
		px = mak4_image_pixels(out, &ow, &oh);

		for (x = 5.25; x < 18.0; x += 0.5) {
			size_t idx = ((size_t)(6.0 * scale) * ow +
			              (size_t)(x * scale)) *
			             4;

			phase &= ((px[idx] > 128) ==
			          (fmod(x - 5.0, 3.0) < 1.0));
		}
		check_that(phase, "tiles repeat from the section's top-left "
		                  "at their natural size");
		{
			size_t i1 = ((size_t)(10.75 * scale) * ow +
			             (size_t)(17.75 * scale)) *
			            4;
			size_t i2 = ((size_t)(6.0 * scale) * ow +
			             (size_t)(18.25 * scale)) *
			            4;
			size_t i3 = ((size_t)(6.0 * scale) * ow +
			             (size_t)(4.75 * scale)) *
			            4;
			size_t i4 = ((size_t)(11.25 * scale) * ow +
			             (size_t)(10.0 * scale)) *
			            4;

			check_that(px[i1 + 3] == 255 && px[i2 + 3] == 0 &&
			                   px[i3 + 3] == 0 && px[i4 + 3] == 0,
			           "tiles fill the section and are clipped "
			           "to it");
		}
		free(px);
		CGImageRelease(out);
		CGImageRelease(piece.image);
	}
	return check_finish("Theme frames");
}
