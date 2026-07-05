// A real Plasma screenshot against KWin's pipeline run on the wallpaper under its panel.
// The wallpaper is placed as Plasma's Image wallpaper does by default (scaled and
// cropped, centred); its fit is checked below the panel. The panel's pixels are then
// modelled as KWin 6.8.2 draws them: blur.cpp (kawase.hpp) on the panel rect with the
// last pass's saturation matrix (Saturation 150), and mak4's Oxygen frame (all borders,
// floating) over it. KWin's noise adds 0-4 levels (mean 2) that the model leaves out.
// Usage: kde-screenshot-compare SCREENSHOT WALLPAPER [STRENGTH] [OUT-PREFIX]
#import <AppKit/AppKit.h>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include "kawase.hpp"
#include "../../src/menubar/panel-image.hpp"

struct RGBA {
	int w = 0, h = 0;
	std::vector<double> p; // premultiplied, 0-255
	double *at(int x, int y) { return &p[((size_t)y * w + x) * 4]; }
	const double *at(int x, int y) const { return &p[((size_t)y * w + x) * 4]; }
};

static RGBA read(CGImageRef image)
{
	RGBA out;
	out.w = (int)CGImageGetWidth(image);
	out.h = (int)CGImageGetHeight(image);
	std::vector<uint8_t> raw((size_t)out.w * out.h * 4);
	CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
	CGContextRef c = CGBitmapContextCreate(raw.data(), out.w, out.h, 8, out.w * 4, cs, kCGImageAlphaPremultipliedLast);
	CGContextDrawImage(c, CGRectMake(0, 0, out.w, out.h), image);
	CGContextRelease(c);
	CGColorSpaceRelease(cs);
	out.p.assign(raw.begin(), raw.end());
	return out;
}

static RGBA load(const char *path)
{
	CGImageSourceRef src = CGImageSourceCreateWithURL((__bridge CFURLRef)[NSURL fileURLWithPath:@(path)], nullptr);
	CGImageRef image = src ? CGImageSourceCreateImageAtIndex(src, 0, nullptr) : nullptr;
	if (!image) {
		fprintf(stderr, "cannot read %s\n", path);
		exit(1);
	}
	RGBA out = read(image);
	CGImageRelease(image);
	CFRelease(src);
	return out;
}

static void save(const RGBA &img, int x0, int y0, int w, int h, const std::string &path)
{
	std::vector<uint8_t> raw((size_t)w * h * 4);
	for (int y = 0; y < h; y++)
		for (int x = 0; x < w; x++)
			for (int k = 0; k < 4; k++)
				raw[((size_t)y * w + x) * 4 + k] = (uint8_t)std::lround(std::clamp(img.at(x0 + x, y0 + y)[k], 0.0, 255.0));
	CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
	CGContextRef c = CGBitmapContextCreate(raw.data(), w, h, 8, w * 4, cs, kCGImageAlphaPremultipliedLast);
	CGImageRef image = CGBitmapContextCreateImage(c);
	CGImageDestinationRef d = CGImageDestinationCreateWithURL((__bridge CFURLRef)[NSURL fileURLWithPath:@(path.c_str())], CFSTR("public.png"), 1, nullptr);
	CGImageDestinationAddImage(d, image, nullptr);
	CGImageDestinationFinalize(d);
	CFRelease(d);
	CGImageRelease(image);
	CGContextRelease(c);
	CGColorSpaceRelease(cs);
}

// Bilinear sample of the wallpaper scaled by s about the screen, offset (ox, oy) in screen pixels.
static void place(const RGBA &wall, double s, double ox, double oy, double x, double y, double out[3])
{
	double u = (x + 0.5 + ox) / s - 0.5, v = (y + 0.5 + oy) / s - 0.5;
	int x0 = (int)std::floor(u), y0 = (int)std::floor(v);
	double fx = u - x0, fy = v - y0;
	auto c = [&](int a, int b) { return wall.at(std::clamp(a, 0, wall.w - 1), std::clamp(b, 0, wall.h - 1)); };
	for (int k = 0; k < 3; k++)
		out[k] = c(x0, y0)[k] * (1 - fx) * (1 - fy) + c(x0 + 1, y0)[k] * fx * (1 - fy) + c(x0, y0 + 1)[k] * (1 - fx) * fy + c(x0 + 1, y0 + 1)[k] * fx * fy;
}

int main(int argc, char **argv)
{
	@autoreleasepool {
		if (argc < 3) {
			fprintf(stderr, "usage: kde-screenshot-compare SCREENSHOT WALLPAPER [STRENGTH] [OUT-PREFIX]\n");
			return 2;
		}
		RGBA shot = load(argv[1]), wall = load(argv[2]);
		int strength = argc > 3 ? atoi(argv[3]) : 15;
		std::string prefix = argc > 4 ? argv[4] : "";
		// Scaled and cropped: cover the screen, centred.
		double s = std::max((double)shot.w / wall.w, (double)shot.h / wall.h);
		double ox = (wall.w * s - shot.w) / 2, oy = (wall.h * s - shot.h) / 2;
		auto fit = [&](double dx, double dy) {
			double sq = 0;
			int n = 0;
			for (int y = 300; y < shot.h - 20; y += 7)
				for (int x = 20; x < shot.w - 20; x += 7) {
					double w[3];
					place(wall, s, ox + dx, oy + dy, x, y, w);
					for (int k = 0; k < 3; k++) {
						double d = shot.at(x, y)[k] - w[k];
						sq += d * d;
					}
					n += 3;
				}
			return std::sqrt(sq / n);
		};
		double best = fit(0, 0), bx = 0, by = 0;
		printf("wallpaper %dx%d scaled %.4f, offset %.1f,%.1f: rms %.2f below the panel\n", wall.w, wall.h, s, ox, oy, best);
		for (double dy = -4; dy <= 4; dy += 0.5)
			for (double dx = -4; dx <= 4; dx += 0.5)
				if (double e = fit(dx, dy); e < best) {
					best = e;
					bx = dx;
					by = dy;
				}
		ox += bx;
		oy += by;
		printf("best shift %+.1f,%+.1f: rms %.2f\n", bx, by, best);
		// The panel: the rows and columns where the screenshot leaves the wallpaper.
		auto off = [&](int x, int y) {
			double w[3], d = 0;
			place(wall, s, ox, oy, x, y, w);
			for (int k = 0; k < 3; k++)
				d = std::max(d, std::fabs(shot.at(x, y)[k] - w[k]));
			return d;
		};
		int top = -1, bottom = -1, left = -1, right = -1, mid = shot.w / 2;
		for (int y = 0; y < 120; y++)
			if (off(mid, y) > 12) {
				if (top < 0)
					top = y;
				bottom = y;
			}
		int row = (top + bottom) / 2;
		for (int x = 0; x < shot.w; x++)
			if (off(x, row) > 12) {
				if (left < 0)
					left = x;
				right = x;
			}
		int pw = right - left + 1, ph = bottom - top + 1;
		printf("panel %d,%d %dx%d\n", left, top, pw, ph);
		std::string error;
		CGImageRef frameImage = menuPanel::image("/opt/homebrew/libexec/mak4/assets/oxygen-panel", "top", 15, pw, ph, 1, error);
		if (!frameImage) {
			fprintf(stderr, "panel artwork: %s\n", error.c_str());
			return 1;
		}
		RGBA frame = read(frameImage);
		CGImageRelease(frameImage);
		std::vector<kawase::Image> under(3, kawase::Image(pw, ph)), blurred;
		for (int y = 0; y < ph; y++)
			for (int x = 0; x < pw; x++) {
				double w[3];
				place(wall, s, ox, oy, left + x, top + y, w);
				for (int k = 0; k < 3; k++)
					under[k].p[(size_t)y * pw + x] = w[k] / 255;
			}
		for (int k = 0; k < 3; k++)
			blurred.push_back(kawase::kwin(under[k], 1, strength));
		const kawase::ColorMatrix M = kawase::saturationMatrix();
		RGBA model = shot, blurOnly = shot;
		for (int y = 0; y < ph; y++)
			for (int x = 0; x < pw; x++) {
				const double *f = frame.at(x, y);
				double *m = model.at(left + x, top + y), *b = blurOnly.at(left + x, top + y);
				size_t i = (size_t)y * pw + x;
				for (int k = 0; k < 3; k++) {
					double v = M.m[k * 5] * blurred[0].p[i] + M.m[k * 5 + 1] * blurred[1].p[i] + M.m[k * 5 + 2] * blurred[2].p[i] + M.m[k * 5 + 3];
					m[k] = f[k] + (1 - f[3] / 255) * 255 * std::clamp(v, 0.0, 1.0);
					b[k] = f[k] + (1 - f[3] / 255) * 255 * std::clamp(blurred[k].p[i], 0.0, 1.0);
				}
			}
		// The body between the task icons and the pager, inside the frame's borders.
		int x0 = left + 380, x1 = left + 1900, y0 = top + 8, y1 = bottom - 8;
		auto stats = [&](const RGBA &m, const char *tag) {
			double sq = 0, sum[3] = {}, worst = 0;
			int n = 0;
			for (int y = y0; y <= y1; y++)
				for (int x = x0; x <= x1; x++)
					for (int k = 0; k < 3; k++) {
						double d = m.at(x, y)[k] - shot.at(x, y)[k];
						sq += d * d;
						sum[k] += d;
						worst = std::max(worst, std::fabs(d));
						n++;
					}
			printf("%-28s rms %5.2f max %5.1f  mean R %+5.1f G %+5.1f B %+5.1f\n", tag, std::sqrt(sq / n), worst, sum[0] * 3 / n, sum[1] * 3 / n, sum[2] * 3 / n);
		};
		stats(model, "KWin 6.8 (blur, saturation)");
		stats(blurOnly, "blur without saturation");
		printf(" x     screenshot     model          blur only      wallpaper   (row %d)\n", (top + bottom) / 2);
		for (int x = x0; x <= x1; x += 100) {
			int y = (top + bottom) / 2;
			double w[3];
			place(wall, s, ox, oy, x, y, w);
			const double *a = shot.at(x, y), *m = model.at(x, y), *b = blurOnly.at(x, y);
			printf("%4d  %3.0f/%3.0f/%3.0f    %3.0f/%3.0f/%3.0f    %3.0f/%3.0f/%3.0f    %3.0f/%3.0f/%3.0f\n", x, a[0], a[1], a[2], m[0], m[1], m[2], b[0], b[1], b[2], w[0], w[1], w[2]);
		}
		if (!prefix.empty()) {
			save(shot, left, 0, pw, top + ph + 20, prefix + "-kde.png");
			save(model, left, 0, pw, top + ph + 20, prefix + "-model.png");
		}
	}
	return 0;
}
