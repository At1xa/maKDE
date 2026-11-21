#include "frame-render.h"
#include "frame.hpp"

#include <algorithm>
#include <cstdio>
#include <exception>
#include <memory>
#include <string>

struct mak4_frame_assets {
	oxygenPanel::Assets assets;

	explicit mak4_frame_assets(const std::string &dir) : assets(dir) {}
};

static void
write_err(char *err, size_t cap, const char *msg)
{
	if (err && cap)
		std::snprintf(err, cap, "%s", msg && *msg ? msg : "Unknown Oxygen frame failure");
}

extern "C" struct mak4_frame_assets *
mak4_frame_assets_open(const char *dir, char *err, size_t err_cap)
{
	try {
		need(dir && *dir, "Missing Oxygen panel directory");
		std::unique_ptr<mak4_frame_assets> box(new mak4_frame_assets(dir));
		write_err(err, err_cap, "");
		if (err && err_cap)
			err[0] = '\0';
		return box.release();
	} catch (const std::exception &e) {
		write_err(err, err_cap, e.what());
	} catch (...) {
		write_err(err, err_cap, "Unknown Oxygen asset failure");
	}
	return nullptr;
}

extern "C" void
mak4_frame_assets_close(struct mak4_frame_assets *assets)
{
	delete assets;
}

extern "C" CGImageRef
mak4_frame_assets_render(const struct mak4_frame_assets *assets,
    const char *side, double w, double h, double scale, double *x_pad,
    double *y_pad, char *err, size_t err_cap)
{
	try {
		need(assets && side && *side, "Missing Oxygen assets or frame side");
		std::string s(side);
		double xp = std::max(assets->assets.at(s + "-left").w,
		    assets->assets.at(s + "-right").w);
		double yp = std::max(assets->assets.at(s + "-top").h,
		    assets->assets.at(s + "-bottom").h);
		CGImageRef image = oxygenPanel::render(assets->assets, s, w, h, scale);
		if (x_pad)
			*x_pad = xp;
		if (y_pad)
			*y_pad = yp;
		if (err && err_cap)
			err[0] = '\0';
		return image;
	} catch (const std::exception &e) {
		write_err(err, err_cap, e.what());
	} catch (...) {
		write_err(err, err_cap, "Unknown Oxygen frame render failure");
	}
	return nullptr;
}
