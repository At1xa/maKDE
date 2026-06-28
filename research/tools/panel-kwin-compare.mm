// The live top panel against KWin drawing the same pixels: the screen below the panel
// window, blurred as plugins/blur/blur.cpp does (panel rect only, clamp-to-edge,
// logical-size copy), contrast-adjusted as plugins/backgroundcontrast does, with
// mak4's Oxygen frame composited over it. Prints max/rms per channel and sample
// pixels. Read-only; needs Screen Recording. Usage: panel-kwin-compare [WINDOW-ID]
#import <AppKit/AppKit.h>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include "kawase.hpp"
#include "../../src/menubar/panel-image.hpp"

static const int strength = 15;
static const double px = 8, py = 8, pw = 1424, ph = 48; // floating top panel, screen points

struct RGBA {
	int w = 0, h = 0;
	std::vector<double> p; // premultiplied, 0-255
	double *at(int x, int y) { return &p[((size_t)y * w + x) * 4]; }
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

static kawase::Image pass(const kawase::Image &src, int w, int h, double offset, bool down)
{
	static const double taps[8][3] = {{-2, 0, 1}, {-1, 1, 2}, {0, 2, 1}, {1, 1, 2}, {2, 0, 1}, {1, -1, 2}, {0, -2, 1}, {-1, -1, 2}};
	kawase::Image out(w, h);
	double d = 0.5 * offset;
	for (int y = 0; y < h; y++)
		for (int x = 0; x < w; x++) {
			double sx = (x + 0.5) * src.w / w, sy = (y + 0.5) * src.h / h, s = 0;
			if (down)
				s = (kawase::sample(src, sx, sy) * 4 + kawase::sample(src, sx - d, sy - d) + kawase::sample(src, sx + d, sy + d) +
				    kawase::sample(src, sx + d, sy - d) + kawase::sample(src, sx - d, sy + d)) / 8;
			else {
				for (auto &t : taps)
					s += kawase::sample(src, sx + t[0] * d, sy + t[1] * d) * t[2];
				s /= 12;
			}
			out.p[(size_t)y * w + x] = s;
		}
	return out;
}

static kawase::Image kwin(const kawase::Image &device, int scale)
{
	auto [iterations, offset] = kawase::strengths()[strength - 1];
	int lw = device.w / scale, lh = device.h / scale;
	kawase::Image logical(lw, lh);
	for (int y = 0; y < lh; y++)
		for (int x = 0; x < lw; x++) {
			double s = 0;
			for (int j = 0; j < scale; j++)
				for (int i = 0; i < scale; i++)
					s += device.at(x * scale + i, y * scale + j);
			logical.p[(size_t)y * lw + x] = s / (scale * scale);
		}
	std::vector<kawase::Image> levels{logical};
	for (int i = 1; i <= iterations; i++)
		levels.push_back(pass(levels.back(), (int)std::lround(lw / double(1 << i)), (int)std::lround(lh / double(1 << i)), offset, true));
	kawase::Image cur = levels[iterations];
	for (int i = iterations; i > 1; i--)
		cur = pass(cur, levels[i - 1].w, levels[i - 1].h, offset, false);
	return pass(cur, device.w, device.h, offset, false);
}

static CGWindowID panelWindow()
{
	NSArray *all = CFBridgingRelease(CGWindowListCopyWindowInfo(kCGWindowListOptionOnScreenOnly, kCGNullWindowID));
	for (NSDictionary *w in all)
		if ([w[(id)kCGWindowOwnerName] isEqual:@"panel-items"] && [w[(id)kCGWindowLayer] intValue] > 0)
			return [w[(id)kCGWindowNumber] unsignedIntValue];
	return 0;
}

int main(int argc, char **argv)
{
	@autoreleasepool {
		CGWindowID panel = argc > 1 ? (CGWindowID)atoi(argv[1]) : panelWindow();
		if (!panel) {
			fprintf(stderr, "no on-screen panel window\n");
			return 1;
		}
		const int scale = (int)NSScreen.mainScreen.backingScaleFactor;
		CGRect rect = CGRectMake(px, py, pw, ph);
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
		CGImageRef live = CGWindowListCreateImage(rect, kCGWindowListOptionOnScreenOnly, kCGNullWindowID, kCGWindowImageBestResolution);
		CGImageRef below = CGWindowListCreateImage(rect, kCGWindowListOptionOnScreenBelowWindow, panel, kCGWindowImageBestResolution);
#pragma clang diagnostic pop
		if (!live || !below) {
			fprintf(stderr, "capture failed (Screen Recording permission?)\n");
			return 1;
		}
		RGBA got = read(live), back = read(below);
		std::string error;
		CGImageRef frameImage = menuPanel::image("/opt/homebrew/libexec/mak4/assets/oxygen-panel", "top", 15, pw, ph, scale, error);
		if (!frameImage) {
			fprintf(stderr, "panel artwork: %s\n", error.c_str());
			return 1;
		}
		RGBA frame = read(frameImage);
		const double l[3] = {.2126, .7152, .0722}, c = .3, in = .5, sat = 1.9, t = (1 - c) / 2;
		std::vector<kawase::Image> blurred;
		for (int k = 0; k < 3; k++) {
			kawase::Image channel(back.w, back.h);
			for (int i = 0; i < back.w * back.h; i++)
				channel.p[i] = back.p[(size_t)i * 4 + k] / 255;
			blurred.push_back(kwin(channel, scale));
		}
		double worst[3] = {}, squares[3] = {};
		int n = 0;
		for (int y = 0; y < got.h; y++)
			for (int x = 0; x < got.w; x++) {
				const double *f = frame.at(x, y), *g = got.at(x, y);
				for (int k = 0; k < 3; k++) {
					double v = t * in;
					for (int j = 0; j < 3; j++)
						v += in * c * ((1 - sat) * l[j] + (k == j ? sat : 0)) * blurred[j].p[(size_t)y * got.w + x];
					double want = f[k] + (1 - f[3] / 255) * 255 * std::clamp(v, 0.0, 1.0), d = std::fabs(g[k] - want);
					worst[k] = std::max(worst[k], d);
					squares[k] += d * d;
				}
				n++;
			}
		printf("live panel vs KWin of the same pixels (max/rms per channel, levels of 255):");
		for (int k = 0; k < 3; k++)
			printf("  %5.1f/%5.1f", worst[k], std::sqrt(squares[k] / n));
		printf("\n x,y pt   below          live           KWin\n");
		for (int xs : {100, 400, 700, 1000, 1300})
			for (int ys : {16, 40}) {
				int x = xs * scale, y = ys * scale;
				const double *f = frame.at(x, y), *g = got.at(x, y), *b = back.at(x, y);
				double want[3];
				for (int k = 0; k < 3; k++) {
					double v = t * in;
					for (int j = 0; j < 3; j++)
						v += in * c * ((1 - sat) * l[j] + (k == j ? sat : 0)) * blurred[j].p[(size_t)y * got.w + x];
					want[k] = f[k] + (1 - f[3] / 255) * 255 * std::clamp(v, 0.0, 1.0);
				}
				printf("%4d,%-3d %3.0f/%3.0f/%3.0f    %3.0f/%3.0f/%3.0f    %3.0f/%3.0f/%3.0f\n", xs, ys, b[0], b[1], b[2], g[0], g[1], g[2], want[0], want[1], want[2]);
			}
	}
	return 0;
}
