/* Native menu-bar style payload builder and north-panel asset staging. */
#define _DARWIN_C_SOURCE
#include <CoreFoundation/CoreFoundation.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include "asset-path.h"
#include "config.h"
#include "kde-core.h"
#include "mkd-style.h"
#include "util.h"

struct mb_style_vals {
	struct kde_rgb col[4]; /* bg, fg, accent, border */
	int iv[5];             /* blur, noise, bgc, height, radius */
	double dv[5];          /* opacity, con, inten, csat, sat */
	unsigned has; /* 1=border 2=radius 4=con 8=inten 16=csat 32=sat */
};

static int
cf_rgb(CFTypeRef v, struct kde_rgb *o)
{
	char h[32];
	double c[3];
	CFIndex i;
	if (!v)
		return 0;
	if (CFGetTypeID(v) == CFStringGetTypeID())
		return CFStringGetCString(v, h, sizeof(h),
		                          kCFStringEncodingUTF8) &&
		       kde_parse_color(h, o);
	if (CFGetTypeID(v) != CFArrayGetTypeID() || CFArrayGetCount(v) != 3)
		return 0;
	for (i = 0; i < 3; i++) {
		CFTypeRef el = CFArrayGetValueAtIndex(v, i);
		if (!el || CFGetTypeID(el) != CFNumberGetTypeID() ||
		    !CFNumberGetValue(el, kCFNumberDoubleType, &c[i]) ||
		    !(c[i] >= 0.0 && c[i] <= 1.0))
			return 0;
	}
	o->r = (int)(c[0] * 255.0 + 0.5);
	o->g = (int)(c[1] * 255.0 + 0.5);
	o->b = (int)(c[2] * 255.0 + 0.5);
	return 1;
}

static int
cf_num(CFTypeRef v, double *out)
{
	return v && CFGetTypeID(v) == CFNumberGetTypeID() &&
	       CFNumberGetValue(v, kCFNumberDoubleType, out);
}

static int
milli_clamp(double v)
{
	if (v >= 10.0)
		return 10000;
	return v > 0.0 ? (int)(v * 1000.0 + 0.5) : 0;
}

static void
apply_cf_style_sec(CFTypeRef obj, int allow_metrics, struct mb_style_vals *s)
{
	/* Higher-priority keys (bg, fg, accent, blurStrength, opacity, height)
	 * apply after fallback keys (background, text, selection, blur,
	 * opacityMode, thickness). */
	static const struct {
		const char *k;
		unsigned char ty, idx, fl;
		short lo, hi;
	} fs[] = {
		{ "background", 0, 0, 0, 0, 0 },
		{ "bg", 0, 0, 0, 0, 0 },
		{ "text", 0, 1, 0, 0, 0 },
		{ "fg", 0, 1, 0, 0, 0 },
		{ "selection", 0, 2, 0, 0, 0 },
		{ "accent", 0, 2, 0, 0, 0 },
		{ "border", 0, 3, 1, 0, 0 },
		{ "blur", 1, 0, 0, 0, 15 },
		{ "blurStrength", 1, 0, 0, 0, 15 },
		{ "noiseStrength", 1, 1, 0, 0, 14 },
		{ "opacityMode", 4, 0, 0, 0, 0 },
		{ "opacity", 2, 0, 0, 0, 1 },
		{ "backgroundContrast", 3, 2, 0, 0, 0 },
		{ "contrast", 2, 1, 4, 0, 10 },
		{ "intensity", 2, 2, 8, 0, 10 },
		{ "contrastSaturation", 2, 3, 16, 0, 10 },
		{ "saturation", 2, 4, 32, 100, 500 },
		{ "thickness", 5, 3, 0, 20, 64 },
		{ "height", 5, 3, 0, 20, 64 },
		{ "radius", 5, 4, 2, 0, 32 },
	};
	size_t i;
	if (!obj || CFGetTypeID(obj) != CFDictionaryGetTypeID())
		return;
	for (i = 0; i < LEN(fs); i++) {
		CFTypeRef v;
		double x;
		int iv;
		if (fs[i].ty == 5 && !allow_metrics)
			continue;
		v = mkd_json_get(obj, fs[i].k);
		if (!v)
			continue;
		if (fs[i].ty == 0) {
			if (cf_rgb(v, &s->col[fs[i].idx]))
				s->has |= fs[i].fl;
		} else if (fs[i].ty == 3) {
			if (CFGetTypeID(v) == CFBooleanGetTypeID())
				s->iv[fs[i].idx] =
					CFBooleanGetValue(v) ? 1 : 0;
			else if (cf_num(v, &x) && (x == 0.0 || x == 1.0))
				s->iv[fs[i].idx] = (int)x;
		} else if (fs[i].ty == 4) {
			char mode[32];
			if (CFGetTypeID(v) == CFStringGetTypeID() &&
			    CFStringGetCString(v, mode, sizeof(mode),
			                       kCFStringEncodingUTF8)) {
				if (!strcmp(mode, "opaque"))
					s->dv[0] = 1.0;
				else if (!strcmp(mode, "translucent"))
					s->dv[0] = 0.70;
				else if (!strcmp(mode, "adaptive"))
					s->dv[0] = 0.85;
			}
		} else if (cf_num(v, &x)) {
			iv = (int)(x + 0.5);
			if (fs[i].ty == 1) {
				s->iv[fs[i].idx] = iv < fs[i].lo ? fs[i].lo :
				                   iv > fs[i].hi ? fs[i].hi :
				                                   iv;
			} else if (fs[i].ty == 2 && x >= fs[i].lo &&
			           x <= fs[i].hi) {
				s->dv[fs[i].idx] = x;
				s->has |= fs[i].fl;
			} else if (fs[i].ty == 5 &&
			           ((fs[i].idx == 3 && !iv) ||
			            (iv >= fs[i].lo && iv <= fs[i].hi))) {
				s->iv[fs[i].idx] = iv;
				s->has |= fs[i].fl;
			}
		}
	}
}

static void
apply_json_style(const char *path, int allow_metrics, struct mb_style_vals *s)
{
	CFMutableDictionaryRef dict = NULL;
	if (!path || mkd_json_load_dict(path, &dict, NULL, 0) <= 0 || !dict) {
		if (dict)
			CFRelease(dict);
		return;
	}
	apply_cf_style_sec(dict, allow_metrics, s);
	CFRelease(dict);
}

static int
parse_ini_flag(const char *v)
{
	return v && (!strcasecmp(v, "true") || !strcasecmp(v, "on") ||
	             !strcasecmp(v, "yes") || (v[0] >= '1' && v[0] <= '9'));
}

static int
stage_menubar_assets(const char *src_dir, char *out_dir, size_t cap)
{
	static const char *const parts[9] = {
		"center",  "top",      "bottom",     "left",        "right",
		"topleft", "topright", "bottomleft", "bottomright",
	};
	char files[19][32];
	char src[PATH_MAX], dst[PATH_MAX], tmp[PATH_MAX];
	struct stat ds, ss, ts;
	struct timespec tv[2];
	size_t i, nf = 0;
	uid_t uid = getuid();
	int have_tsv = 0;

	if (!src_dir || !*src_dir ||
	    snprintf(out_dir, cap, "/tmp/mkd-menubar-assets-%u",
	             (unsigned)uid) >= (int)cap)
		return 0;
	snprintf(src, sizeof(src), "%s/pieces.tsv", src_dir);
	if (!mkd_file_exists(src))
		return 0;
	if (mkdir(out_dir, 0755) < 0 && errno != EEXIST)
		return 0;
	if (lstat(out_dir, &ds) < 0 || !S_ISDIR(ds.st_mode) ||
	    ds.st_uid != uid)
		return 0;
	if ((ds.st_mode & 07777) != 0755)
		chmod(out_dir, 0755);
	snprintf(files[nf++], sizeof(files[0]), "pieces.tsv");
	for (i = 0; i < LEN(parts); i++) {
		snprintf(files[nf++], sizeof(files[0]), "north-%s.png",
		         parts[i]);
		snprintf(files[nf++], sizeof(files[0]), "mask-north-%s.png",
		         parts[i]);
	}
	for (i = 0; i < nf; i++) {
		snprintf(src, sizeof(src), "%s/%s", src_dir, files[i]);
		snprintf(dst, sizeof(dst), "%s/%s", out_dir, files[i]);
		if (stat(src, &ss) < 0 || !S_ISREG(ss.st_mode)) {
			unlink(dst);
			continue;
		}
		if (lstat(dst, &ts) == 0 && S_ISREG(ts.st_mode) &&
		    ts.st_uid == uid && (ts.st_mode & 07777) == 0644 &&
		    ts.st_size == ss.st_size &&
		    ts.st_mtimespec.tv_sec == ss.st_mtimespec.tv_sec &&
		    ts.st_mtimespec.tv_nsec == ss.st_mtimespec.tv_nsec) {
			if (i == 0)
				have_tsv = 1;
			continue;
		}
		snprintf(tmp, sizeof(tmp), "%s/.%s.%d.tmp", out_dir, files[i],
		         (int)getpid());
		unlink(tmp);
		tv[0] = ss.st_atimespec;
		tv[1] = ss.st_mtimespec;
		if (!mkd_copy_file(src, tmp, 0644) && !chmod(tmp, 0644) &&
		    (utimensat(AT_FDCWD, tmp, tv, AT_SYMLINK_NOFOLLOW), 1) &&
		    !rename(tmp, dst)) {
			if (i == 0)
				have_tsv = 1;
		} else {
			unlink(tmp);
		}
	}
	return have_tsv;
}

void
mkd_menubar_style_build(const char *root, const char *settings,
                        const char *menu_config, char *kawase, size_t ksz,
                        char *style, size_t ssz)
{
	static const char *const cs[5][2] = {
		{ "Colors:Window", "BackgroundNormal" },
		{ "Colors:Window", "ForegroundNormal" },
		{ "Colors:Selection", "BackgroundNormal" },
		{ "Colors:Window", "DecorationFocus" },
		{ "WM", "activeBackground" },
	};
	static const char *const pk[3] = { "contrast", "intensity",
	                                   "saturation" };
	static const double ddk[3] = { 0.45, 0.60, 1.70 };
	static const double dlt[3] = { 0.30, 1.40, 1.70 };
	struct mb_style_vals s;
	char p[PATH_MAX], as[PATH_MAX], staged[PATH_MAX], val[PATH_MAX];
	char tname[256] = "oxygen";
	char *raw;
	CFMutableDictionaryRef cdoc = NULL, tdoc = NULL;
	int th_blur = 1, th_ce = 0, dk, cv[3] = { 1000, 1000, 1000 }, i;
	int has_assets;
	double thc[3] = { -1.0, -1.0, -1.0 };

	memset(&s, 0, sizeof(s));
	s.col[0] = (struct kde_rgb){ 41, 46, 51 };
	s.col[1] = (struct kde_rgb){ 230, 231, 232 };
	s.col[2] = (struct kde_rgb){ 56, 102, 153 };
	s.iv[0] = 15;
	s.iv[1] = 5;
	s.iv[2] = 1;
	s.dv[0] = 0.85;

	snprintf(p, sizeof(p), "%s/config/menubar.json", root);
	apply_json_style(p, 0, &s);
	if (settings && *settings &&
	    mkd_config_load(settings, &cdoc, NULL, 0) > 0 && cdoc)
		mkd_json_str(cdoc, "theme", tname, sizeof(tname));
	if (settings && *settings &&
	    mkd_theme_file(settings, tname, p, sizeof(p)) &&
	    mkd_json_load_dict(p, &tdoc, NULL, 0) > 0 && tdoc) {
		if (mkd_json_str(tdoc, "colorFile", val, sizeof(val)) &&
		    mkd_file_exists(val) && (raw = read_text(val))) {
			for (i = 0; i < 5; i++) {
				if (kde_ini_get_buf(raw, cs[i][0], cs[i][1],
				                    val, sizeof(val)) &&
				    kde_parse_color(val,
				                    &s.col[i < 2 ? i : 2]) &&
				    i >= 2)
					break;
			}
			free(raw);
		}
		if (mkd_json_str(tdoc, "accent", val, sizeof(val)))
			kde_parse_color(val, &s.col[2]);
	}
	if (tdoc)
		CFRelease(tdoc);
	if (cdoc) {
		apply_cf_style_sec(mkd_json_get(cdoc, "panel"), 0, &s);
		apply_cf_style_sec(mkd_json_get(cdoc, "menubar"), 1, &s);
		CFRelease(cdoc);
	}
	if (menu_config && *menu_config)
		apply_json_style(menu_config, 1, &s);
	if (!mkd_asset_dir(root, "panel", as, sizeof(as)))
		snprintf(as, sizeof(as), "%s/build/assets/panel", root);
	snprintf(p, sizeof(p), "%s/plasmarc", as);
	if (mkd_file_exists(p) && (raw = read_text(p))) {
		if (kde_ini_get_buf(raw, "BlurBehindEffect", "enabled", val,
		                    sizeof(val)))
			th_blur = parse_ini_flag(val);
		if (kde_ini_get_buf(raw, "ContrastEffect", "enabled", val,
		                    sizeof(val)))
			th_ce = parse_ini_flag(val);
		for (i = 0; i < 3; i++) {
			if (kde_ini_get_buf(raw, "ContrastEffect", pk[i], val,
			                    sizeof(val)))
				thc[i] = strtod(val, NULL);
		}
		free(raw);
	}
	if (!th_blur)
		s.iv[0] = 0;
	has_assets = stage_menubar_assets(as, staged, sizeof(staged));
	if (!(s.has & 1)) {
		s.col[3].r = (s.col[0].r * 4 + s.col[1].r) / 5;
		s.col[3].g = (s.col[0].g * 4 + s.col[1].g) / 5;
		s.col[3].b = (s.col[0].b * 4 + s.col[1].b) / 5;
	}
	dk = (0.2126 * s.col[0].r + 0.7152 * s.col[0].g +
	      0.0722 * s.col[0].b) < 127.5;
	if ((s.has & 28) || (s.iv[2] && th_ce)) {
		for (i = 0; i < 3; i++)
			cv[i] = milli_clamp((s.has & (4U << i)) ? s.dv[i + 1] :
			                    thc[i] >= 0.0       ? thc[i] :
			                    dk                  ? ddk[i] :
			                                          dlt[i]);
	} else if (s.has & 32) {
		cv[2] = milli_clamp(s.dv[4] / 100.0);
	}
	if (s.iv[0] > 0)
		snprintf(kawase, ksz, "kawase-on %d %d %d %d %d", s.iv[0],
		         cv[2], s.iv[1], cv[0], cv[1]);
	else
		snprintf(kawase, ksz, "kawase-off");
	if (has_assets)
		snprintf(style, ssz,
		         "style-set "
		         "{\"bg\":\"#%02x%02x%02x\",\"fg\":\"#%02x%02x%02x\""
		         ",\"accent\":\"#%02x%02x%02x\",\"border\":\"#%02x%"
		         "02x%02x\","
		         "\"height\":%d,\"radius\":%d,\"blur\":%d,\"opacity\":"
		         "%.2f,"
		         "\"assets\":\"%s\"}",
		         s.col[0].r, s.col[0].g, s.col[0].b, s.col[1].r,
		         s.col[1].g, s.col[1].b, s.col[2].r, s.col[2].g,
		         s.col[2].b, s.col[3].r, s.col[3].g, s.col[3].b,
		         s.iv[3], s.iv[4], s.iv[0], s.dv[0], staged);
	else
		snprintf(style, ssz,
		         "style-set "
		         "{\"bg\":\"#%02x%02x%02x\",\"fg\":\"#%02x%02x%02x\""
		         ",\"accent\":\"#%02x%02x%02x\",\"border\":\"#%02x%"
		         "02x%02x\","
		         "\"height\":%d,\"radius\":%d,\"blur\":%d,\"opacity\":"
		         "%.2f}",
		         s.col[0].r, s.col[0].g, s.col[0].b, s.col[1].r,
		         s.col[1].g, s.col[1].b, s.col[2].r, s.col[2].g,
		         s.col[2].b, s.col[3].r, s.col[3].g, s.col[3].b,
		         s.iv[3], s.iv[4], s.iv[0], s.dv[0]);
}
