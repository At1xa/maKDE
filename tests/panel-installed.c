#define _DARWIN_C_SOURCE
#include <ApplicationServices/ApplicationServices.h>
#include <dlfcn.h>
#include <limits.h>
#include <mach-o/loader.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "../src/dock/fade-channel.h"
#include "../src/menubar/skylight-build.h"
#include "helpers.h"

extern CFUUIDRef CGDisplayCreateUUIDFromDisplayID(uint32_t);

struct panel_output {
	unsigned display;
	unsigned long long space;
	unsigned long long wall;
	int visible;
	int on_space;
	int fullscreen;
	int has_panel_height;
	int has_composition;
	int has_allocation;
	double panel_height;
	unsigned long native_menu_height;
	double popup_edge;
	double pose;
	CGRect frame;
	unsigned tray_layers;
	unsigned raster_layers;
	unsigned widget_layers;
	unsigned pixel_rejects;
	unsigned menu_layers;
	CGRect tasks;
	double menu_start;
	double status_width;
	double tray_right;
};

struct panel_space {
	pid_t host_pid;
	pid_t front_pid;
	unsigned display;
	unsigned long long space;
	unsigned long long wall;
	unsigned long long live_space;
	unsigned long long live_wall;
	int running;
	int on_space;
	int visible;
	int fullscreen;
	int live_fullscreen;
	int is_bottom;
	int overview;
	double panel_height;
	CGRect frame;
	CGRect display_bounds;
};

struct output {
	unsigned window;
	unsigned long long space;
	CGRect frame;
	int found, shown;
};

static int
dict_int(CFDictionaryRef d, CFStringRef key, long *out)
{
	CFTypeRef v = d ? CFDictionaryGetValue(d, key) : NULL;
	long tmp = 0;

	if (!v || CFGetTypeID(v) != CFNumberGetTypeID() ||
	    !CFNumberGetValue((CFNumberRef)v, kCFNumberLongType, &tmp))
		return 0;
	if (out)
		*out = tmp;
	return 1;
}

static int
dict_u64(CFDictionaryRef d, CFStringRef key, uint64_t *out)
{
	CFTypeRef v = d ? CFDictionaryGetValue(d, key) : NULL;
	unsigned long long tmp = 0;

	if (!v || CFGetTypeID(v) != CFNumberGetTypeID() ||
	    !CFNumberGetValue((CFNumberRef)v, kCFNumberLongLongType,
	                      (long long *)&tmp))
		return 0;
	if (out)
		*out = (uint64_t)tmp;
	return 1;
}

static int
space_is_fullscreen(uint64_t *space_out, uint64_t *wall_out)
{
	typedef uint32_t (*main_conn_fn)(void);
	typedef CFArrayRef (*copy_spaces_fn)(uint32_t);
	static main_conn_fn fn_conn;
	static copy_spaces_fn fn_spaces;
	static int loaded;
	CFArrayRef displays;
	CFUUIDRef uuid;
	CFStringRef ustr = NULL;
	char target[64] = "";
	CFIndex i, n;
	int fs = 0;

	if (space_out)
		*space_out = 0;
	if (wall_out)
		*wall_out = 0;
	if (!loaded) {
		void *h = dlopen(
			"/System/Library/PrivateFrameworks/SkyLight.framework/"
			"SkyLight",
			RTLD_LAZY);
		if (h) {
			fn_conn =
				(main_conn_fn)dlsym(h, "SLSMainConnectionID");
			fn_spaces = (copy_spaces_fn)dlsym(
				h, "SLSCopyManagedDisplaySpaces");
		}
		loaded = 1;
	}
	if (!fn_conn || !fn_spaces)
		return 0;
	if ((uuid = CGDisplayCreateUUIDFromDisplayID(CGMainDisplayID()))) {
		ustr = CFUUIDCreateString(NULL, uuid);
		CFRelease(uuid);
		if (ustr) {
			CFStringGetCString(ustr, target, sizeof(target),
			                   kCFStringEncodingUTF8);
			CFRelease(ustr);
		}
	}
	displays = fn_spaces(fn_conn());
	if (!displays)
		return 0;
	n = CFArrayGetCount(displays);
	for (i = 0; i < n; i++) {
		CFDictionaryRef d = CFArrayGetValueAtIndex(displays, i);
		CFStringRef ident =
			d ? CFDictionaryGetValue(d,
			                         CFSTR("Display Identifier")) :
			    NULL;
		CFDictionaryRef cur, wall;
		char buf[64];
		long type = 0;
		uint64_t sp = 0, wp = 0;

		if (!d || CFGetTypeID(d) != CFDictionaryGetTypeID())
			continue;
		if (!ident || CFGetTypeID(ident) != CFStringGetTypeID() ||
		    !CFStringGetCString(ident, buf, sizeof(buf),
		                        kCFStringEncodingUTF8))
			continue;
		if (!((target[0] && !strcmp(buf, target)) ||
		      (n == 1 && !strcmp(buf, "Main"))))
			continue;
		cur = CFDictionaryGetValue(d, CFSTR("Current Space"));
		if (!cur || CFGetTypeID(cur) != CFDictionaryGetTypeID())
			break;
		(void)dict_u64(cur, CFSTR("id64"), &sp);
		if (dict_int(cur, CFSTR("type"), &type) && type == 4) {
			long wtype = -1;

			fs = 1;
			wall = CFDictionaryGetValue(cur, CFSTR("WallSpace"));
			if (wall &&
			    CFGetTypeID(wall) == CFDictionaryGetTypeID() &&
			    dict_int(wall, CFSTR("type"), &wtype) &&
			    wtype == 6)
				(void)dict_u64(wall, CFSTR("id64"), &wp);
		}
		if (space_out)
			*space_out = sp;
		if (wall_out)
			*wall_out = wp;
		break;
	}
	CFRelease(displays);
	return fs;
}

static char *
panel_host_request(int message)
{
	CFMessagePortRef host;
	CFDataRef reply = NULL;
	char *text = NULL;
	CFIndex len;

	host = CFMessagePortCreateRemote(NULL, CFSTR("org.makde.panel.host"));
	if (!host)
		return NULL;
	if (CFMessagePortSendRequest(host, message, NULL, .2, .2,
	                             kCFRunLoopDefaultMode,
	                             &reply) == kCFMessagePortSuccess &&
	    reply) {
		len = CFDataGetLength(reply);
		text = (char *)malloc((size_t)len + 1);
		if (text) {
			memcpy(text, CFDataGetBytePtr(reply), (size_t)len);
			text[len] = '\0';
		}
	}
	if (reply)
		CFRelease(reply);
	CFRelease(host);
	return text;
}

static int
query_outputs(struct panel_space *st, struct panel_output **outputs_out,
              size_t *count_out)
{
	char *status, *line, *next, *p;
	struct panel_output *arr = NULL, *cur = NULL;
	size_t nout = 0, cap = 0;
	uint64_t sp = 0, wl = 0;
	int pid = 0, front = 0, overview = 0;
	unsigned long long hdr_space = 0;

	memset(st, 0, sizeof(*st));
	*outputs_out = NULL;
	*count_out = 0;
	st->display_bounds = CGDisplayBounds(CGMainDisplayID());
	st->live_fullscreen = space_is_fullscreen(&sp, &wl);
	st->live_space = sp;
	st->live_wall = wl;
	st->fullscreen = st->live_fullscreen;
	st->space = sp;
	st->wall = wl;
	if (!(status = panel_host_request(1)))
		return 0;
	if (sscanf(status,
	           "PASS: panel host replies; pid=%d space=%llu front=%d "
	           "overview=%d",
	           &pid, &hdr_space, &front, &overview) == 4 &&
	    pid > 0) {
		st->running = 1;
		st->host_pid = (pid_t)pid;
		st->front_pid = (pid_t)front;
		st->overview = overview;
		if (!st->space)
			st->space = hdr_space;
	}
	for (line = status; line && *line; line = next) {
		unsigned disp = 0, tray = 0, raster = 0, applets = 0;
		unsigned rejects = 0, layers = 0;
		unsigned long long lsp = 0, lwall = 0;
		int vis = 0, on_sp = 0, fs = 0;
		double fx = 0, fy = 0, fw = 0, fh = 0, pose = 0;
		double tx = 0, ty = 0, tw = 0, th = 0;
		double mstart = 0, swidth = 0, tright = 0;

		if ((next = strchr(line, '\n')))
			*next++ = '\0';
		if (sscanf(line,
		           " display=%u space=%llu visible=%d onSpace=%d "
		           "fullscreen=%d wall=%llu frame={{%lf, %lf}, {%lf, "
		           "%lf}} pose=%lf",
		           &disp, &lsp, &vis, &on_sp, &fs, &lwall, &fx, &fy,
		           &fw, &fh, &pose) == 11) {
			if (nout == cap) {
				size_t ncap = cap ? cap * 2 : 4;
				struct panel_output *grown =
					realloc(arr, ncap * sizeof(*arr));

				if (!grown) {
					free(arr);
					free(status);
					return 0;
				}
				arr = grown;
				cap = ncap;
			}
			cur = &arr[nout++];
			memset(cur, 0, sizeof(*cur));
			cur->display = disp;
			cur->space = lsp;
			cur->visible = vis;
			cur->on_space = on_sp != 0;
			cur->fullscreen = fs;
			cur->wall = lwall;
			cur->frame = CGRectMake(fx, fy, fw, fh);
			cur->pose = pose;
			if (cur->on_space) {
				st->on_space = 1;
				st->display = disp;
				st->space = lsp;
				st->visible = vis;
				st->fullscreen = fs;
				st->wall = lwall;
				st->frame = cur->frame;
				st->is_bottom =
					fy <
					st->display_bounds.size.height * 0.5;
			}
			continue;
		}
		if (!cur)
			continue;
		if ((p = strstr(line, "panelHeight=")) &&
		    sscanf(p, "panelHeight=%lf", &cur->panel_height) == 1) {
			cur->has_panel_height = 1;
			if (cur->on_space)
				st->panel_height = cur->panel_height;
		}
		if ((p = strstr(line, "nativeMenuHeight=")))
			cur->native_menu_height = strtoul(p + 17, NULL, 10);
		if (sscanf(line,
		           " trayLayers=%u rasterLayers=%u widgetLayers=%u "
		           "pixelRejects=%u menuLayers=%u",
		           &tray, &raster, &applets, &rejects, &layers) == 5) {
			cur->has_composition = 1;
			cur->tray_layers = tray;
			cur->raster_layers = raster;
			cur->widget_layers = applets;
			cur->pixel_rejects = rejects;
			cur->menu_layers = layers;
		}
		if ((p = strstr(line, "popupEdge=")))
			cur->popup_edge = strtod(p + 10, NULL);
		if (sscanf(line,
		           " tasks={{%lf, %lf}, {%lf, %lf}} menuStart=%lf "
		           "statusWidth=%lf trayRight=%lf",
		           &tx, &ty, &tw, &th, &mstart, &swidth,
		           &tright) == 7) {
			cur->has_allocation = 1;
			cur->tasks = CGRectMake(tx, ty, tw, th);
			cur->menu_start = mstart;
			cur->status_width = swidth;
			cur->tray_right = tright;
		}
	}
	free(status);
	if (!st->running) {
		free(arr);
		return 0;
	}
	*outputs_out = arr;
	*count_out = nout;
	return 1;
}

static int
read_dock_frame(CGRect *frame)
{
	uint32_t (*sls_conn)(void);
	void (*sls_rect)(uint32_t, CGRect *, int32_t *, int32_t *);
	CGRect r = { { INFINITY, INFINITY }, { 0, 0 } };
	int32_t reason = INT32_MIN, orient = INT32_MIN;
	uint32_t cid;

	dlopen("/System/Library/PrivateFrameworks/SkyLight.framework/SkyLight",
	       RTLD_LAZY | RTLD_GLOBAL);
	sls_conn = mkd_skylight_sym("SLSMainConnectionID");
	sls_rect = mkd_skylight_sym("SLSGetDockRectWithOrientation");
	if (!sls_conn || !sls_rect)
		return 0;
	(void)CGMainDisplayID();
	if (!(cid = sls_conn()))
		return 0;
	sls_rect(cid, &r, &reason, &orient);
	if (!isfinite(r.origin.x) || !isfinite(r.origin.y) ||
	    !isfinite(r.size.width) || !isfinite(r.size.height) ||
	    r.size.width < 0 || r.size.height < 0 ||
	    reason == INT32_MIN || orient == INT32_MIN)
		return 0;
	*frame = r;
	return 1;
}

static void
check_dock_reservation(const struct panel_space *st)
{
	CGRect frame;

	if (!read_dock_frame(&frame))
		return;
	if (frame.size.width <= 0 || frame.size.height <= 0)
		return;
	if (st->is_bottom && st->visible && !st->fullscreen) {
		double top = frame.origin.y + frame.size.height;
		double ptop = st->frame.origin.y + st->panel_height;

		CHECK(top <= ptop + 2.0 ||
		      !CGRectIntersectsRect(frame, st->frame));
	} else {
		CHECK(frame.origin.y >= st->display_bounds.size.height ||
		      frame.size.height <= 1.0 ||
		      !CGRectIntersectsRect(frame, st->frame));
	}
}

static int
integer(CFDictionaryRef window, CFStringRef key)
{
	CFNumberRef number = CFDictionaryGetValue(window, key);
	int value = 0;

	CHECK(number && CFNumberGetValue(number, kCFNumberIntType, &value));
	return value;
}

int
main(int argc, char **argv)
{
	char windows[65536], *line, *next, *at;
	struct panel_space st;
	struct panel_output *parsed = NULL;
	struct output *outputs;
	CFArrayRef listed;
	CFDictionaryRef window;
	CFBooleanRef shown;
	CFIndex i;
	size_t count = 0, capacity = 1, parsed_count = 0, j, k, m, matched;
	unsigned id;
	unsigned long long parent;
	int active = 0;
	double primary = CGDisplayBounds(CGMainDisplayID()).size.height;
	CGRect frame;

	(void)argv;
	CHECK(argc == 1);
	if (!query_outputs(&st, &parsed, &parsed_count)) {
		fputs("FAIL: panel host not running\n", stderr);
		return 1;
	}
	CHECK(st.running && st.host_pid > 0 && st.front_pid > 0 &&
	      !st.overview);
	CHECK(mkd_fade_channel_read(windows, sizeof(windows), NULL));
	for (at = windows; *at; at++)
		capacity += *at == '\n';
	outputs = calloc(capacity, sizeof(*outputs));
	CHECK(outputs);
	for (line = windows; line && *line; line = next) {
		if ((next = strchr(line, '\n')))
			next++;
		if (sscanf(line, "%u %llu", &id, &parent) != 2)
			continue;
		CHECK(id && parent);
		for (j = 0; j < count; j++)
			CHECK(outputs[j].window != id);
		outputs[count].window = id;
		outputs[count++].space = parent;
	}
	CHECK(count > 0);
	listed = CGWindowListCopyWindowInfo(kCGWindowListOptionAll,
	                                    kCGNullWindowID);
	CHECK(listed);
	for (i = 0; i < CFArrayGetCount(listed); i++) {
		window = CFArrayGetValueAtIndex(listed, i);
		if (integer(window, kCGWindowOwnerPID) != st.host_pid ||
		    integer(window, kCGWindowLayer) !=
		            CGWindowLevelForKey(kCGStatusWindowLevelKey) + 1)
			continue;
		id = (unsigned)integer(window, kCGWindowNumber);
		for (j = 0; j < count && outputs[j].window != id; j++)
			;
		CHECK(j < count &&
		      CGRectMakeWithDictionaryRepresentation(
			      CFDictionaryGetValue(window, kCGWindowBounds),
			      &frame) &&
		      frame.size.width > 0 && frame.size.height > 0);
		outputs[j].frame = frame;
		outputs[j].found = 1;
		shown = CFDictionaryGetValue(window, kCGWindowIsOnscreen);
		outputs[j].shown = shown && CFBooleanGetValue(shown);
	}
	for (m = 0; m < parsed_count; m++) {
		const struct panel_output *o = &parsed[m];

		CHECK(o->display && o->space && o->frame.size.width > 0 &&
		      o->frame.size.height > 0);
		active += o->on_space;
		matched = 0;
		for (k = 0; k < count; k++) {
			double ow = o->frame.size.width;
			double oh = o->frame.size.height;

			if (outputs[k].space != o->space)
				continue;
			if (!o->visible && !outputs[k].found) {
				matched++;
				continue;
			}
			frame = outputs[k].frame;
			if (!outputs[k].found ||
			    fabs(frame.origin.x - o->frame.origin.x) >= 1 ||
			    fabs(frame.origin.y -
			         (primary - o->frame.origin.y - oh)) >= 1 ||
			    fabs(frame.size.width - ow) >= 1 ||
			    fabs(frame.size.height - oh) >= 1)
				continue;
			if (o->on_space)
				CHECK(outputs[k].shown == o->visible);
			matched++;
		}
		CHECK(matched == 1);
		if (o->on_space) {
			CHECK(o->fullscreen == st.live_fullscreen);
			if (st.live_space)
				CHECK(o->space == st.live_space);
			if (st.live_fullscreen && st.live_wall)
				CHECK(o->wall == st.live_wall);
			if (!o->fullscreen)
				CHECK(o->visible);
		}
		CHECK(o->has_panel_height && o->panel_height > 0);
		CHECK(o->has_composition && o->menu_layers <= 1 &&
		      o->raster_layers <= o->tray_layers &&
		      o->widget_layers <= o->tray_layers);
		CHECK(o->has_allocation &&
		      o->tasks.size.height == o->panel_height &&
		      o->tasks.origin.x >= 0 && o->tasks.size.width > 0 &&
		      o->menu_start >=
		              o->tasks.origin.x + o->tasks.size.width &&
		      o->menu_start <= o->tray_right && o->status_width >= 0 &&
		      o->tray_right <= o->frame.size.width);
	}
	CHECK(active > 0 && parsed_count == count);
	check_dock_reservation(&st);
	printf("PASS: installed panel owns exactly %zu declared outputs; "
	       "WindowServer frames, task/menu/tray allocation, dock "
	       "reservation and current visibility agree\n",
	       count);
	CFRelease(listed);
	free(outputs);
	free(parsed);
	return 0;
}
