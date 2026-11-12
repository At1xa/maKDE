/* Unified JSON configuration (~/.config/makde/config.json) and theme
 * definitions (~/.config/makde/themes/<name>.json). */
#define _DARWIN_C_SOURCE
#include <CoreFoundation/CoreFoundation.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "color.h"
#include "util.h"
#include "config.h"

#define IS_T(x, t) ((x) && CFGetTypeID(x) == CF##t##GetTypeID())
#define WS(p) ((p) += strspn((p), " \t\n\r"))
#define JDG(p) \
        (isdigit((unsigned char)*(p)) && ((p) += strspn((p), "0123456789"), 1))

static unsigned
jhex4(const char *s)
{
	unsigned v = 0, c;
	int i;

	for (i = 0; i < 4; i++) {
		c = (unsigned char)s[i];
		if (!isxdigit((int)c))
			return 0x10000;
		v = (v << 4) | (c <= '9' ? c - '0' : (c | 32) - 'a' + 10);
	}
	return v;
}

static CFStringRef
jstr(const char **pp)
{
	static const char es[] = "\"\\/bfnrt", ev[] = "\"\\/\b\f\n\r\t";
	static const unsigned char uh[5] = { 0, 0, 0xC0, 0xE0, 0xF0 };
	const char *p = *pp, *e;
	struct mkd_sb b = { 0 };
	CFStringRef s = NULL;
	unsigned u, u2;
	char utf[4];
	int n, k;

	if (*p++ != '"')
		return NULL;
	while (*p && *p != '"') {
		if ((unsigned char)*p < 0x20)
			goto fail;
		if (*p != '\\') {
			mkd_sb_addc(&b, *p++);
			continue;
		}
		p++;
		if (*p && (e = strchr(es, *p))) {
			mkd_sb_addc(&b, ev[e - es]);
			p++;
			continue;
		}
		if (*p++ != 'u' || (u = jhex4(p)) > 0xFFFF ||
		    (u & 0xFC00) == 0xDC00)
			goto fail;
		p += 4;
		if ((u & 0xFC00) == 0xD800) {
			if (p[0] != '\\' || p[1] != 'u' ||
			    (u2 = jhex4(p + 2)) > 0xFFFF ||
			    (u2 & 0xFC00) != 0xDC00)
				goto fail;
			p += 6;
			u = 0x10000 + ((u - 0xD800) << 10) + (u2 - 0xDC00);
		}
		n = 1 + (u >= 0x80) + (u >= 0x800) + (u >= 0x10000);
		for (k = n; --k; u >>= 6)
			utf[k] = (char)(0x80 | (u & 63));
		utf[0] = (char)(uh[n] | u);
		mkd_sb_add(&b, utf, (size_t)n);
	}
	if (*p != '"')
		goto fail;
	s = CFStringCreateWithBytes(NULL,
	                            (const UInt8 *)(b.data ? b.data : ""),
	                            (CFIndex)b.len, kCFStringEncodingUTF8, 0);
	*pp = p + 1;
fail:
	mkd_sb_free(&b);
	return s;
}

static CFTypeRef
jval(const char **pp, int dep)
{
	const char *p = *pp, *s;
	char *e;
	double num;
	CFTypeRef c, v;
	CFStringRef k;
	int ob, cl;

	WS(p);
	if (dep > 64 || !*p)
		return NULL;
	if (*p == '"') {
		*pp = p;
		return jstr(pp);
	}
	if (!strncmp(p, "true", 4)) {
		*pp = p + 4;
		return CFRetain(kCFBooleanTrue);
	}
	if (!strncmp(p, "null", 4)) {
		*pp = p + 4;
		return CFRetain(kCFNull);
	}
	if (!strncmp(p, "false", 5)) {
		*pp = p + 5;
		return CFRetain(kCFBooleanFalse);
	}
	if (*p != '{' && *p != '[') {
		s = p;
		if (*p == '-')
			p++;
		if ((*p == '0' ? (p++, 0) : !JDG(p)) ||
		    (*p == '.' && (++p, !JDG(p))) ||
		    ((*p == 'e' || *p == 'E') &&
		     (p += 1 + (p[1] == '+' || p[1] == '-'), !JDG(p))))
			return NULL;
		errno = 0;
		num = strtod(s, &e);
		if (errno || e != p || !isfinite(num))
			return NULL;
		*pp = p;
		return CFNumberCreate(NULL, kCFNumberDoubleType, &num);
	}
	ob = *p++ == '{';
	cl = ob ? '}' : ']';
	c = ob ? (CFTypeRef)CFDictionaryCreateMutable(
			 NULL, 0, &kCFTypeDictionaryKeyCallBacks,
			 &kCFTypeDictionaryValueCallBacks) :
	         (CFTypeRef)CFArrayCreateMutable(NULL, 0,
	                                         &kCFTypeArrayCallBacks);
	if (!c)
		return NULL;
	for (WS(p); *p != cl; WS(p)) {
		k = NULL;
		if (ob) {
			k = jstr(&p);
			WS(p);
			if (!k || *p++ != ':') {
				if (k)
					CFRelease(k);
				CFRelease(c);
				return NULL;
			}
		}
		v = jval(&p, dep + 1);
		if (!v) {
			if (k)
				CFRelease(k);
			CFRelease(c);
			return NULL;
		}
		if (ob) {
			CFDictionarySetValue((CFMutableDictionaryRef)c, k, v);
			CFRelease(k);
		} else {
			CFArrayAppendValue((CFMutableArrayRef)c, v);
		}
		CFRelease(v);
		WS(p);
		if (*p == cl)
			break;
		if (*p++ != ',') {
			CFRelease(c);
			return NULL;
		}
		WS(p);
		if (*p == cl) {
			CFRelease(c);
			return NULL;
		}
	}
	*pp = p + 1;
	return c;
}

CFTypeRef
mkd_json_decode(const char *text)
{
	const char *p = text;
	CFTypeRef v;

	if (!text || !(v = jval(&p, 0)))
		return NULL;
	WS(p);
	if (*p) {
		CFRelease(v);
		return NULL;
	}
	return v;
}

static int
cfstr_cmp(const void *a, const void *b)
{
	return (int)CFStringCompare(*(const CFStringRef *)a,
	                            *(const CFStringRef *)b, 0);
}

static void
sb_cstr_json(const char *s, struct mkd_sb *out)
{
	static const char ec[] = "\"\\\b\f\n\r\t", ev[] = "\"\\bfnrt";
	const char *p, *e;

	mkd_sb_addc(out, '"');
	for (p = s ? s : ""; *p; p++) {
		if ((e = strchr(ec, *p)))
			mkd_sb_addf(out, "\\%c", ev[e - ec]);
		else if ((unsigned char)*p < 0x20)
			mkd_sb_addf(out, "\\u%04x", (unsigned char)*p);
		else
			mkd_sb_addc(out, *p);
	}
	mkd_sb_addc(out, '"');
}

static void
jenc_str(CFStringRef s, struct mkd_sb *o)
{
	char stack[256];
	CFIndex n = CFStringGetLength(s) * 4 + 1;
	char *b = (size_t)n <= sizeof(stack) ? stack : emalloc((size_t)n);

	if (!CFStringGetCString(s, b, n, kCFStringEncodingUTF8))
		*b = '\0';
	sb_cstr_json(b, o);
	if (b != stack)
		free(b);
}

void
mkd_json_encode(CFTypeRef value, struct mkd_sb *out, int indent)
{
	CFIndex i, n;
	CFStringRef *ks = NULL;
	double num = 0;
	int ob;

	if (!value || IS_T(value, Null)) {
		mkd_sb_adds(out, "null");
		return;
	}
	if (IS_T(value, Boolean)) {
		mkd_sb_adds(out, CFBooleanGetValue((CFBooleanRef)value) ?
		                         "true" :
		                         "false");
		return;
	}
	if (IS_T(value, Number)) {
		CFNumberGetValue((CFNumberRef)value, kCFNumberDoubleType,
		                 &num);
		mkd_sb_addf(out, "%.16g", num);
		return;
	}
	if (IS_T(value, String)) {
		jenc_str((CFStringRef)value, out);
		return;
	}
	if (!IS_T(value, Array) && !IS_T(value, Dictionary))
		return;
	ob = IS_T(value, Dictionary);
	n = ob ? CFDictionaryGetCount((CFDictionaryRef)value) :
	         CFArrayGetCount((CFArrayRef)value);
	if (!n) {
		mkd_sb_adds(out, ob ? "{}" : "[]");
		return;
	}
	if (ob) {
		ks = emalloc((size_t)n * sizeof(*ks));
		CFDictionaryGetKeysAndValues((CFDictionaryRef)value,
		                             (const void **)ks, NULL);
		qsort(ks, (size_t)n, sizeof(*ks), cfstr_cmp);
	}
	mkd_sb_adds(out, ob ? "{\n" : "[\n");
	for (i = 0; i < n; i++) {
		mkd_sb_addf(out, "%*s", indent + 2, "");
		if (ob) {
			jenc_str(ks[i], out);
			mkd_sb_adds(out, ": ");
		}
		mkd_json_encode(
			ob ? CFDictionaryGetValue((CFDictionaryRef)value,
			                          ks[i]) :
			     CFArrayGetValueAtIndex((CFArrayRef)value, i),
			out, indent + 2);
		mkd_sb_adds(out, i + 1 < n ? ",\n" : "\n");
	}
	mkd_sb_addf(out, "%*s%c", indent, "", ob ? '}' : ']');
	free(ks);
}

CFTypeRef
mkd_json_get(CFTypeRef obj, const char *key)
{
	CFStringRef s;
	CFTypeRef v = NULL;

	if (!IS_T(obj, Dictionary) || !key)
		return NULL;
	s = CFStringCreateWithCString(NULL, key, kCFStringEncodingUTF8);
	if (s) {
		v = CFDictionaryGetValue((CFDictionaryRef)obj, s);
		CFRelease(s);
	}
	return v;
}

int
mkd_json_str(CFTypeRef obj, const char *key, char *out, size_t cap)
{
	CFTypeRef v = mkd_json_get(obj, key);

	if (!out || !cap)
		return 0;
	out[0] = '\0';
	if (!IS_T(v, String))
		return 0;
	return CFStringGetCString((CFStringRef)v, out, (CFIndex)cap,
	                          kCFStringEncodingUTF8) &&
	       out[0] != '\0';
}

int
mkd_json_bool(CFTypeRef obj, const char *key, int fallback)
{
	CFTypeRef v = mkd_json_get(obj, key);
	double num = 0;

	if (IS_T(v, Boolean))
		return CFBooleanGetValue((CFBooleanRef)v) ? 1 : 0;
	if (IS_T(v, Number) &&
	    CFNumberGetValue((CFNumberRef)v, kCFNumberDoubleType, &num))
		return num != 0.0;
	return fallback;
}

void
mkd_json_set(CFMutableDictionaryRef dict, const char *key, CFTypeRef val)
{
	CFStringRef k;

	if (!dict || !key || !val)
		return;
	k = CFStringCreateWithCString(NULL, key, kCFStringEncodingUTF8);
	if (!k)
		return;
	CFDictionarySetValue(dict, k, val);
	CFRelease(k);
}

void
mkd_json_set_str(CFMutableDictionaryRef dict, const char *key, const char *val)
{
	CFStringRef v;

	if (!dict || !key)
		return;
	v = CFStringCreateWithCString(NULL, val ? val : "",
	                              kCFStringEncodingUTF8);
	if (!v)
		return;
	mkd_json_set(dict, key, v);
	CFRelease(v);
}

void
mkd_json_set_bool(CFMutableDictionaryRef dict, const char *key, int val)
{
	mkd_json_set(dict, key, val ? kCFBooleanTrue : kCFBooleanFalse);
}

CFMutableDictionaryRef
mkd_json_ensure_dict(CFMutableDictionaryRef parent, const char *key)
{
	CFTypeRef cur;
	CFMutableDictionaryRef sub;

	if (!parent || !key)
		return NULL;
	cur = mkd_json_get(parent, key);
	if (IS_T(cur, Dictionary))
		return (CFMutableDictionaryRef)cur;
	sub = CFDictionaryCreateMutable(NULL, 0,
	                                &kCFTypeDictionaryKeyCallBacks,
	                                &kCFTypeDictionaryValueCallBacks);
	if (!sub)
		return NULL;
	mkd_json_set(parent, key, sub);
	CFRelease(sub);
	return sub;
}

static int
valid_settings(const char *settings, char *out, size_t cap)
{
	return settings && *settings && strcmp(settings, "/.config/makde") &&
	       out && cap;
}

int
mkd_slugify(const char *name, char *out, size_t cap)
{
	size_t i = 0;
	const char *p;

	if (!name || !*name || !out || cap < 2)
		return 0;
	for (p = name; *p && i + 1 < cap; p++) {
		unsigned char c = (unsigned char)*p;
		out[i++] = isalnum(c) || c == '.' || c == '_' || c == '-' ?
		                   (char)c :
		                   '-';
	}
	out[i] = '\0';
	return out[0] && strcmp(out, ".") && strcmp(out, "..");
}

int
mkd_config_file(const char *settings, char *out, size_t cap)
{
	int n;

	if (!valid_settings(settings, out, cap))
		return 0;
	n = snprintf(out, cap, "%s/config.json", settings);
	return n > 0 && (size_t)n < cap;
}

int
mkd_theme_dir(const char *settings, char *out, size_t cap)
{
	int n;

	if (!valid_settings(settings, out, cap))
		return 0;
	n = snprintf(out, cap, "%s/themes", settings);
	return n > 0 && (size_t)n < cap;
}

int
mkd_theme_file(const char *settings, const char *name, char *out, size_t cap)
{
	char slug[256];
	int n;

	if (!valid_settings(settings, out, cap) ||
	    !mkd_slugify(name, slug, sizeof(slug)))
		return 0;
	n = snprintf(out, cap, "%s/themes/%s.json", settings, slug);
	return n > 0 && (size_t)n < cap;
}

void
mkd_theme_def_free(struct mkd_theme_def *d)
{
	if (!d)
		return;
	free(d->name);
	free(d->look_and_feel);
	free(d->plasma_theme);
	free(d->color_scheme);
	free(d->color_file);
	free(d->icon_theme);
	free(d->decoration);
	free(d->accent);
	free(d->font);
	memset(d, 0, sizeof(*d));
}

int
mkd_theme_def_load(const char *settings, const char *name,
                   struct mkd_theme_def *out)
{
	char path[PATH_MAX], buf[PATH_MAX];
	CFMutableDictionaryRef d = NULL;
	char **slots[9];
	static const char *const keys[9] = { "name",        "lookAndFeel",
	                                     "plasmaTheme", "colorScheme",
	                                     "colorFile",   "iconTheme",
	                                     "decoration",  "accent",
	                                     "font" };
	size_t i;

	if (!out)
		return 0;
	memset(out, 0, sizeof(*out));
	if (!mkd_theme_file(settings, name, path, sizeof(path)) ||
	    mkd_json_load_dict(path, &d, NULL, 0) <= 0 || !d) {
		if (d)
			CFRelease(d);
		return 0;
	}
	slots[0] = &out->name;
	slots[1] = &out->look_and_feel;
	slots[2] = &out->plasma_theme;
	slots[3] = &out->color_scheme;
	slots[4] = &out->color_file;
	slots[5] = &out->icon_theme;
	slots[6] = &out->decoration;
	slots[7] = &out->accent;
	slots[8] = &out->font;
	for (i = 0; i < 9; i++)
		if (mkd_json_str(d, keys[i], buf, sizeof(buf)))
			*slots[i] = copy_string(buf);
	CFRelease(d);
	return 1;
}

int
mkd_theme_def_save(const char *settings, const struct mkd_theme_def *def)
{
	char path[PATH_MAX];
	CFMutableDictionaryRef d;
	int rc;

	if (!def || !mkd_theme_file(settings, def->name, path, sizeof(path)))
		return -1;
	d = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks,
	                              &kCFTypeDictionaryValueCallBacks);
	if (!d)
		return -1;
	mkd_json_set_str(d, "name", def->name ? def->name : "");
	mkd_json_set_str(d, "lookAndFeel",
	                 def->look_and_feel ? def->look_and_feel : "");
	mkd_json_set_str(d, "plasmaTheme",
	                 def->plasma_theme ? def->plasma_theme : "");
	mkd_json_set_str(d, "colorScheme",
	                 def->color_scheme ? def->color_scheme : "");
	mkd_json_set_str(d, "colorFile",
	                 def->color_file ? def->color_file : "");
	mkd_json_set_str(d, "iconTheme",
	                 def->icon_theme ? def->icon_theme : "");
	mkd_json_set_str(d, "decoration",
	                 def->decoration ? def->decoration : "");
	mkd_json_set_str(d, "accent", def->accent ? def->accent : "");
	if (def->font && *def->font)
		mkd_json_set_str(d, "font", def->font);
	rc = mkd_json_save_file(path, d);
	CFRelease(d);
	return rc;
}

int
mkd_json_load_dict(const char *path, CFMutableDictionaryRef *out, char *err,
                   size_t err_cap)
{
	char *raw;
	struct stat sb;
	CFTypeRef parsed;
	int fd, er, has_sb;

	if (err && err_cap)
		err[0] = '\0';
	if (!path || !*path || !out)
		return -1;
	fd = open(path, O_RDONLY | O_CLOEXEC);
	if (fd < 0) {
		er = errno;
		if (er == ENOENT && lstat(path, &sb) < 0 && errno == ENOENT) {
			*out = CFDictionaryCreateMutable(
				NULL, 0, &kCFTypeDictionaryKeyCallBacks,
				&kCFTypeDictionaryValueCallBacks);
			return *out ? 0 : -1;
		}
		if (err && err_cap)
			snprintf(err, err_cap, "cannot read %s: %s", path,
			         strerror(er));
		return -1;
	}
	has_sb = fstat(fd, &sb) == 0;
	raw = read_descriptor(fd, 0);
	er = errno;
	close(fd);
	if (!raw) {
		if (err && err_cap)
			snprintf(err, err_cap, "cannot read %s: %s", path,
			         strerror(er));
		return -1;
	}
	if (has_sb && S_ISREG(sb.st_mode) &&
	    (off_t)strlen(raw) != sb.st_size) {
		free(raw);
		if (err && err_cap)
			snprintf(err, err_cap, "malformed JSON: %s", path);
		return -1;
	}
	parsed = mkd_json_decode(raw);
	free(raw);
	if (!IS_T(parsed, Dictionary)) {
		if (parsed)
			CFRelease(parsed);
		if (err && err_cap)
			snprintf(err, err_cap, "invalid JSON: %s", path);
		return -1;
	}
	*out = (CFMutableDictionaryRef)parsed;
	return 1;
}

static int
save_sb_atomic(const char *path, struct mkd_sb *sb)
{
	char dir[PATH_MAX];
	int rc;

	snprintf(dir, sizeof(dir), "%s", path);
	if (mkd_parent_dir(dir) && mkd_mkdir_p(dir) < 0)
		rc = -1;
	else
		rc = sb->data ?
		             mkd_write_atomic(path, sb->data, sb->len, 0644) :
		             -1;
	mkd_sb_free(sb);
	return rc;
}

int
mkd_json_save_file(const char *path, CFTypeRef value)
{
	struct mkd_sb sb = { 0 };

	if (!path || !*path || !value)
		return -1;
	mkd_json_encode(value, &sb, 0);
	mkd_sb_addc(&sb, '\n');
	return save_sb_atomic(path, &sb);
}

static void
merge_dict_entry(const void *key, const void *value, void *ctx)
{
	CFDictionarySetValue((CFMutableDictionaryRef)ctx, key, value);
}

CFMutableDictionaryRef
mkd_config_resolve_section(CFMutableDictionaryRef doc, const char *src_path,
                           const char *root, const char *section)
{
	static const char *const root_keys[] = { "theme",        "icons",
	                                         "panel",        "menubar",
	                                         "dock",         "finder",
	                                         "windowButtons" };
	char def_src[PATH_MAX];
	CFMutableDictionaryRef base = NULL;
	CFTypeRef sub;
	int is_unified, has_root = 0, def_ok = 0;
	size_t i;

	if (!doc || !src_path || !section || !*section)
		return doc;
	is_unified = mkd_ends(src_path, "/config.json", 0);
	if (is_unified && root && *root &&
	    snprintf(def_src, sizeof(def_src), "%s/config/%s.json", root,
	             section) < (int)sizeof(def_src))
		def_ok = 1;
	sub = mkd_json_get(doc, section);
	if (IS_T(sub, Dictionary)) {
		if (def_ok &&
		    mkd_json_load_dict(def_src, &base, NULL, 0) > 0 && base) {
			CFDictionaryApplyFunction((CFDictionaryRef)sub,
			                          merge_dict_entry, base);
		} else {
			if (base)
				CFRelease(base);
			base = CFDictionaryCreateMutableCopy(
				NULL, 0, (CFDictionaryRef)sub);
		}
		if (base) {
			CFRelease(doc);
			return base;
		}
		return doc;
	}
	if (!is_unified || !def_ok)
		return doc;
	for (i = 0; i < sizeof(root_keys) / sizeof(*root_keys); i++)
		if (mkd_json_get(doc, root_keys[i])) {
			has_root = 1;
			break;
		}
	if ((has_root || !CFDictionaryGetCount(doc)) &&
	    mkd_json_load_dict(def_src, &base, NULL, 0) > 0 && base) {
		CFRelease(doc);
		return base;
	}
	if (base)
		CFRelease(base);
	return doc;
}

CFMutableDictionaryRef
mkd_config_resolve_panel(CFMutableDictionaryRef doc, const char *src_path,
                         const char *root)
{
	return mkd_config_resolve_section(doc, src_path, root, "panel");
}

int
mkd_config_load(const char *settings, CFMutableDictionaryRef *out, char *err,
                size_t err_cap)
{
	char path[PATH_MAX];

	if (!mkd_config_file(settings, path, sizeof(path))) {
		*out = CFDictionaryCreateMutable(
			NULL, 0, &kCFTypeDictionaryKeyCallBacks,
			&kCFTypeDictionaryValueCallBacks);
		return *out ? 0 : -1;
	}
	return mkd_json_load_dict(path, out, err, err_cap);
}

int
mkd_config_active_theme(const char *settings, char *name, size_t cap,
                        struct mkd_theme_def *def_out)
{
	char tmp[256];
	char *dst = name && cap ? name : tmp;
	size_t dcap = name && cap ? cap : sizeof(tmp);
	CFMutableDictionaryRef cdoc = NULL;
	int loaded = 0;

	snprintf(dst, dcap, "oxygen");
	if (settings && *settings) {
		if (mkd_config_load(settings, &cdoc, NULL, 0) > 0 && cdoc)
			mkd_json_str(cdoc, "theme", dst, dcap);
		if (cdoc)
			CFRelease(cdoc);
		if (def_out)
			loaded = mkd_theme_def_load(settings, dst, def_out);
	} else if (def_out) {
		memset(def_out, 0, sizeof(*def_out));
	}
	return loaded;
}

static int
hex_byte(double x)
{
	int v = (int)lround(x * 255.0);
	return v < 0 ? 0 : v > 255 ? 255 : v;
}

int
mkd_json_color_rgb(CFTypeRef v, double rgb[3])
{
	char buf[32];
	double rgba[4];
	CFIndex i;

	if (!v || !rgb)
		return 0;
	if (IS_T(v, String) &&
	    CFStringGetCString((CFStringRef)v, buf, sizeof(buf),
	                       kCFStringEncodingUTF8)) {
		if (!mkd_parse_hex_rgba(buf, rgba, NULL, 0))
			return 0;
		rgb[0] = rgba[0];
		rgb[1] = rgba[1];
		rgb[2] = rgba[2];
		return 1;
	}
	if (!IS_T(v, Array) || CFArrayGetCount((CFArrayRef)v) != 3)
		return 0;
	for (i = 0; i < 3; i++) {
		CFTypeRef el = CFArrayGetValueAtIndex((CFArrayRef)v, i);
		if (!IS_T(el, Number) ||
		    !CFNumberGetValue((CFNumberRef)el, kCFNumberDoubleType,
		                      &rgb[i]) ||
		    !(rgb[i] >= 0.0 && rgb[i] <= 1.0))
			return 0;
	}
	return 1;
}

static int
cf_to_hex_color(CFTypeRef v, char out[8])
{
	double c[3];

	if (!mkd_json_color_rgb(v, c))
		return 0;
	snprintf(out, 8, "#%02x%02x%02x", hex_byte(c[0]), hex_byte(c[1]),
	         hex_byte(c[2]));
	return 1;
}

enum cfg_kind {
	CK_STR,
	CK_BOOL,
	CK_NUM,
	CK_NUM_NULL,
	CK_COLOR,
	CK_DICT,
	CK_ARR,
	CK_CLOCK,
	CK_TOGGLE,
	CK_SUB,
	CK_DROP
};

struct cfg_field {
	const char *key;
	enum cfg_kind kind;
	const char *sdef;
	double ndef;
	const struct cfg_field *sub;
	size_t nsub;
};

static int
key_in_fields(const char *k, const struct cfg_field *fs, size_t n)
{
	size_t i;

	for (i = 0; i < n; i++)
		if (!strcmp(k, fs[i].key))
			return 1;
	return 0;
}

static void
emit_extra_keys(struct mkd_sb *out, int indent, CFTypeRef dict,
                const struct cfg_field *known, size_t nknown)
{
	CFIndex i, n;
	CFStringRef *ks;
	size_t ek = 0, k;
	char kb[256];

	if (!IS_T(dict, Dictionary))
		return;
	n = CFDictionaryGetCount((CFDictionaryRef)dict);
	if (!n)
		return;
	ks = emalloc((size_t)n * sizeof(*ks));
	CFDictionaryGetKeysAndValues((CFDictionaryRef)dict, (const void **)ks,
	                             NULL);
	for (i = 0; i < n; i++)
		if (CFStringGetCString(ks[i], kb, sizeof(kb),
		                       kCFStringEncodingUTF8) &&
		    !key_in_fields(kb, known, nknown))
			ks[ek++] = ks[i];
	if (!ek) {
		free(ks);
		return;
	}
	qsort(ks, ek, sizeof(*ks), cfstr_cmp);
	if (out->len > 0 && out->data[out->len - 1] == '\n') {
		out->data[out->len - 1] = ',';
		mkd_sb_addc(out, '\n');
	}
	for (k = 0; k < ek; k++) {
		mkd_sb_addf(out, "%*s", indent, "");
		jenc_str(ks[k], out);
		mkd_sb_adds(out, ": ");
		mkd_json_encode(
			CFDictionaryGetValue((CFDictionaryRef)dict, ks[k]),
			out, indent);
		mkd_sb_adds(out, k + 1 < ek ? ",\n" : "\n");
	}
	free(ks);
}

static void emit_field(struct mkd_sb *out, int indent, CFTypeRef dict,
                       const struct cfg_field *f);

static void
emit_fields(struct mkd_sb *out, int indent, CFTypeRef dict,
            const struct cfg_field *fs, size_t n)
{
	size_t i;
	int first = 1;

	for (i = 0; i < n; i++) {
		if (fs[i].kind == CK_DROP)
			continue;
		if (!first)
			mkd_sb_adds(out, ",\n");
		first = 0;
		emit_field(out, indent, dict, &fs[i]);
	}
	if (!first)
		mkd_sb_addc(out, '\n');
	emit_extra_keys(out, indent, dict, fs, n);
}

static void
emit_field(struct mkd_sb *out, int indent, CFTypeRef dict,
           const struct cfg_field *f)
{
	static const struct cfg_field toggle_f[] = { { "enabled", CK_BOOL,
	                                               NULL, 0, NULL, 0 } };
	CFTypeRef v = mkd_json_get(dict, f->key);
	char buf[1024], hex[8];
	double num;

	mkd_sb_addf(out, "%*s\"%s\": ", indent, "", f->key);
	switch (f->kind) {
	case CK_STR:
		sb_cstr_json(IS_T(v, String) &&
		                             CFStringGetCString(
						     (CFStringRef)v, buf,
						     sizeof(buf),
						     kCFStringEncodingUTF8) ?
		                     buf :
		                     (f->sdef ? f->sdef : ""),
		             out);
		break;
	case CK_BOOL:
		mkd_sb_adds(out, mkd_json_bool(dict, f->key, (int)f->ndef) ?
		                         "true" :
		                         "false");
		break;
	case CK_NUM:
	case CK_NUM_NULL:
		if (IS_T(v, Number) &&
		    CFNumberGetValue((CFNumberRef)v, kCFNumberDoubleType,
		                     &num))
			mkd_sb_addf(out, "%.16g", num);
		else if (f->kind == CK_NUM_NULL)
			mkd_sb_adds(out, "null");
		else
			mkd_sb_addf(out, "%.16g", f->ndef);
		break;
	case CK_COLOR:
		if (!cf_to_hex_color(v, hex))
			snprintf(hex, sizeof(hex), "%s", f->sdef);
		mkd_sb_addf(out, "\"%s\"", hex);
		break;
	case CK_CLOCK:
		if (!IS_T(v, Dictionary)) {
			mkd_sb_adds(out, mkd_json_bool(dict, f->key, 0) ?
			                         "true" :
			                         "false");
			break;
		}
		/* fallthrough */
	case CK_DICT:
		if (!IS_T(v, Dictionary) ||
		    !CFDictionaryGetCount((CFDictionaryRef)v))
			mkd_sb_adds(out, "{}");
		else
			mkd_json_encode(v, out, indent);
		break;
	case CK_ARR:
		if (!IS_T(v, Array) || !CFArrayGetCount((CFArrayRef)v))
			mkd_sb_adds(out, "[]");
		else
			mkd_json_encode(v, out, indent);
		break;
	case CK_TOGGLE:
		mkd_sb_addf(out, "{\n%*s\"enabled\": %s\n", indent + 2, "",
		            mkd_json_bool(v, "enabled", (int)f->ndef) ?
		                    "true" :
		                    "false");
		emit_extra_keys(out, indent + 2, v, toggle_f, 1);
		mkd_sb_addf(out, "%*s}", indent, "");
		break;
	case CK_SUB:
		mkd_sb_adds(out, "{\n");
		emit_fields(out, indent + 2, v, f->sub, f->nsub);
		mkd_sb_addf(out, "%*s}", indent, "");
		break;
	case CK_DROP:
		break;
	}
}

static void
emit_section(struct mkd_sb *out, const char *name, CFTypeRef dict,
             const struct cfg_field *fs, size_t n, int comma)
{
	mkd_sb_addf(out, "  \"%s\": {\n", name);
	emit_fields(out, 4, dict, fs, n);
	mkd_sb_adds(out, comma ? "  },\n" : "  }\n");
}

static void
format_config(CFDictionaryRef cfg, struct mkd_sb *out)
{
	static const struct cfg_field root_f[] = {
		{ "theme", CK_STR, "oxygen", 0, NULL, 0 },
		{ "panel", CK_DROP, NULL, 0, NULL, 0 },
		{ "menubar", CK_DROP, NULL, 0, NULL, 0 },
		{ "dock", CK_DROP, NULL, 0, NULL, 0 },
		{ "finder", CK_DROP, NULL, 0, NULL, 0 },
		{ "windowButtons", CK_TOGGLE, NULL, 1, NULL, 0 },
		{ "icons", CK_DROP, NULL, 0, NULL, 0 },
		{ "modules", CK_DROP, NULL, 0, NULL, 0 }
	};
	static const struct cfg_field task_f[] = {
		{ "enabled", CK_BOOL, NULL, 1, NULL, 0 },
		{ "iconSpacing", CK_NUM, NULL, 0, NULL, 0 },
		{ "showBadges", CK_BOOL, NULL, 1, NULL, 0 },
		{ "showToolTips", CK_BOOL, NULL, 1, NULL, 0 },
		{ "showOnlyCurrentDesktop", CK_BOOL, NULL, 0, NULL, 0 },
		{ "showOnlyMinimized", CK_BOOL, NULL, 0, NULL, 0 },
		{ "middleClickAction", CK_STR, "newInstance", 0, NULL, 0 }
	};
	static const struct cfg_field gmenu_f[] = {
		{ "enabled", CK_BOOL, NULL, 1, NULL, 0 },
		{ "compactView", CK_BOOL, NULL, 0, NULL, 0 }
	};
	static const struct cfg_field tray_f[] = {
		{ "enabled", CK_BOOL, NULL, 1, NULL, 0 },
		{ "iconSpacing", CK_NUM, NULL, 2, NULL, 0 },
		{ "scaleIconsToFit", CK_BOOL, NULL, 0, NULL, 0 },
		{ "reverseIconOrder", CK_BOOL, NULL, 0, NULL, 0 },
		{ "showAllItems", CK_BOOL, NULL, 0, NULL, 0 },
		{ "hiddenItems", CK_ARR, NULL, 0, NULL, 0 },
		{ "shownItems", CK_ARR, NULL, 0, NULL, 0 }
	};
	static const struct cfg_field panel_f[] = {
		{ "enabled", CK_BOOL, NULL, 1, NULL, 0 },
		{ "location", CK_STR, "top", 0, NULL, 0 },
		{ "thickness", CK_NUM, NULL, 48, NULL, 0 },
		{ "floating", CK_BOOL, NULL, 1, NULL, 0 },
		{ "lengthMode", CK_STR, "fill", 0, NULL, 0 },
		{ "alignment", CK_STR, "center", 0, NULL, 0 },
		{ "offset", CK_NUM, NULL, 0, NULL, 0 },
		{ "minLength", CK_NUM, NULL, 0, NULL, 0 },
		{ "maxLength", CK_NUM, NULL, 0, NULL, 0 },
		{ "opacityMode", CK_STR, "adaptive", 0, NULL, 0 },
		{ "blurStrength", CK_NUM, NULL, 15, NULL, 0 },
		{ "noiseStrength", CK_NUM, NULL, 5, NULL, 0 },
		{ "backgroundContrast", CK_BOOL, NULL, 1, NULL, 0 },
		{ "contrast", CK_NUM_NULL, NULL, 0, NULL, 0 },
		{ "intensity", CK_NUM_NULL, NULL, 0, NULL, 0 },
		{ "contrastSaturation", CK_NUM_NULL, NULL, 0, NULL, 0 },
		{ "shadow", CK_BOOL, NULL, 1, NULL, 0 },
		{ "font", CK_STR, "", 0, NULL, 0 },
		{ "useThemeFont", CK_BOOL, NULL, 0, NULL, 0 },
		{ "fontSize", CK_NUM, NULL, 14, NULL, 0 },
		{ "clock", CK_CLOCK, NULL, 0, NULL, 0 },
		{ "fullscreenReveal", CK_BOOL, NULL, 1, NULL, 0 },
		{ "customViews", CK_BOOL, NULL, 1, NULL, 0 },
		{ "dockTilePlugins", CK_BOOL, NULL, 1, NULL, 0 },
		{ "background", CK_COLOR, "#292e33", 0, NULL, 0 },
		{ "text", CK_COLOR, "#e6e7e8", 0, NULL, 0 },
		{ "selection", CK_COLOR, "#386699", 0, NULL, 0 },
		{ "selectionText", CK_COLOR, "#e6e7e8", 0, NULL, 0 },
		{ "taskManager", CK_SUB, NULL, 0, task_f, LEN(task_f) },
		{ "globalMenu", CK_SUB, NULL, 0, gmenu_f, LEN(gmenu_f) },
		{ "systemTray", CK_SUB, NULL, 0, tray_f, LEN(tray_f) },
		{ "backgroundOwner", CK_DROP, NULL, 0, NULL, 0 },
		{ "integrated", CK_DROP, NULL, 0, NULL, 0 }
	};
	static const struct cfg_field mb_f[] = {
		{ "enabled", CK_BOOL, NULL, 0, NULL, 0 },
		{ "thickness", CK_NUM, NULL, 24, NULL, 0 },
		{ "floating", CK_BOOL, NULL, 0, NULL, 0 },
		{ "opacityMode", CK_STR, "adaptive", 0, NULL, 0 },
		{ "blurStrength", CK_NUM, NULL, 15, NULL, 0 },
		{ "noiseStrength", CK_NUM, NULL, 5, NULL, 0 },
		{ "backgroundContrast", CK_BOOL, NULL, 1, NULL, 0 },
		{ "contrast", CK_NUM_NULL, NULL, 0, NULL, 0 },
		{ "intensity", CK_NUM_NULL, NULL, 0, NULL, 0 },
		{ "contrastSaturation", CK_NUM_NULL, NULL, 0, NULL, 0 },
		{ "font", CK_STR, "", 0, NULL, 0 },
		{ "useThemeFont", CK_BOOL, NULL, 0, NULL, 0 },
		{ "fontSize", CK_NUM, NULL, 14, NULL, 0 },
		{ "background", CK_COLOR, "#292e33", 0, NULL, 0 },
		{ "text", CK_COLOR, "#f2f2f2", 0, NULL, 0 },
		{ "selection", CK_COLOR, "#386699", 0, NULL, 0 },
		{ "selectionText", CK_DROP, NULL, 0, NULL, 0 },
		{ "alignment", CK_DROP, NULL, 0, NULL, 0 },
		{ "clock", CK_DROP, NULL, 0, NULL, 0 },
		{ "customViews", CK_DROP, NULL, 0, NULL, 0 },
		{ "integrated", CK_DROP, NULL, 0, NULL, 0 },
		{ "lengthMode", CK_DROP, NULL, 0, NULL, 0 },
		{ "location", CK_DROP, NULL, 0, NULL, 0 }
	};
	static const struct cfg_field dock_f[] = {
		{ "background", CK_TOGGLE, NULL, 0, NULL, 0 },
		{ "finderIcon", CK_TOGGLE, NULL, 0, NULL, 0 },
		{ "trashIcon", CK_TOGGLE, NULL, 0, NULL, 0 }
	};
	static const struct cfg_field finder_f[] = {
		{ "preferences", CK_TOGGLE, NULL, 1, NULL, 0 },
		{ "folderPreviews", CK_TOGGLE, NULL, 1, NULL, 0 }
	};
	static const struct cfg_field icons_f[] = {
		{ "enabled", CK_BOOL, NULL, 0, NULL, 0 },
		{ "places", CK_DICT, NULL, 0, NULL, 0 },
		{ "apps", CK_DICT, NULL, 0, NULL, 0 }
	};

	mkd_sb_adds(out, "{\n");
	emit_field(out, 2, cfg, &root_f[0]);
	mkd_sb_adds(out, ",\n");
	emit_section(out, "panel", mkd_json_get(cfg, "panel"), panel_f,
	             LEN(panel_f), 1);
	emit_section(out, "menubar", mkd_json_get(cfg, "menubar"), mb_f,
	             LEN(mb_f), 1);
	emit_section(out, "dock", mkd_json_get(cfg, "dock"), dock_f,
	             LEN(dock_f), 1);
	emit_section(out, "finder", mkd_json_get(cfg, "finder"), finder_f,
	             LEN(finder_f), 1);
	emit_field(out, 2, cfg, &root_f[5]);
	mkd_sb_adds(out, ",\n");
	emit_section(out, "icons", mkd_json_get(cfg, "icons"), icons_f,
	             LEN(icons_f), 0);
	emit_extra_keys(out, 2, cfg, root_f, LEN(root_f));
	mkd_sb_adds(out, "}\n");
}

int
mkd_config_save_path(const char *path, CFDictionaryRef cfg)
{
	struct mkd_sb sb = { 0 };

	if (!path || !*path || !cfg)
		return -1;
	format_config(cfg, &sb);
	return save_sb_atomic(path, &sb);
}

int
mkd_config_save(const char *settings, CFDictionaryRef cfg)
{
	char path[PATH_MAX];

	if (!mkd_config_file(settings, path, sizeof(path)))
		return -1;
	return mkd_config_save_path(path, cfg);
}

int
mkd_config_icons_enabled(const char *settings)
{
	CFMutableDictionaryRef cfg = NULL;
	CFTypeRef icons;
	int on = 0;

	if (mkd_config_load(settings, &cfg, NULL, 0) < 0 || !cfg)
		return 0;
	icons = mkd_json_get(cfg, "icons");
	on = mkd_json_bool(icons, "enabled", 0);
	CFRelease(cfg);
	return on;
}

int
mkd_config_set_icons_enabled(const char *settings, int enabled)
{
	CFMutableDictionaryRef cfg = NULL, icons;
	int rc;

	if (mkd_config_load(settings, &cfg, NULL, 0) < 0 || !cfg)
		return -1;
	if (!(icons = mkd_json_ensure_dict(cfg, "icons"))) {
		CFRelease(cfg);
		return -1;
	}
	mkd_json_set_bool(icons, "enabled", enabled);
	rc = mkd_config_save(settings, cfg);
	CFRelease(cfg);
	return rc;
}

int
mkd_config_get_dock_path(const char *settings, const char *part_sub, char *out,
                         size_t cap)
{
	CFMutableDictionaryRef cfg = NULL;
	CFTypeRef dock, part;
	int ok = 0;

	if (out && cap)
		out[0] = '\0';
	if (!settings || !*settings || !part_sub || !*part_sub || !out || !cap)
		return 0;
	if (mkd_config_load(settings, &cfg, NULL, 0) <= 0 || !cfg) {
		if (cfg)
			CFRelease(cfg);
		return 0;
	}
	dock = mkd_json_get(cfg, "dock");
	part = mkd_json_get(dock, part_sub);
	ok = mkd_json_str(part, "path", out, cap);
	CFRelease(cfg);
	return ok;
}

int
mkd_config_set_dock_path(const char *settings, const char *part_sub,
                         const char *path)
{
	CFMutableDictionaryRef cfg = NULL, dock, part;
	CFStringRef pk;
	int rc;

	if (!settings || !*settings || !part_sub || !*part_sub)
		return -1;
	if (mkd_config_load(settings, &cfg, NULL, 0) < 0 || !cfg)
		return -1;
	if (!(dock = mkd_json_ensure_dict(cfg, "dock")) ||
	    !(part = mkd_json_ensure_dict(dock, part_sub))) {
		CFRelease(cfg);
		return -1;
	}
	if (!path || !*path || !strcmp(path, "default")) {
		pk = CFStringCreateWithCString(NULL, "path",
		                               kCFStringEncodingUTF8);
		if (pk) {
			CFDictionaryRemoveValue(part, pk);
			CFRelease(pk);
		}
	} else {
		mkd_json_set_str(part, "path", path);
	}
	rc = mkd_config_save(settings, cfg);
	CFRelease(cfg);
	return rc;
}

enum {
	SET_INT,
	SET_STR,
	SET_FREE_STR,
	SET_BOOL,
	SET_CONTRAST
};

struct setting_spec {
	const char *key, *sub, *json, *def_s, *choices, *err_msg;
	int kind, def_panel, def_mb;
	long lo, hi_panel, hi_mb;
	unsigned secs; /* 1=panel, 2=menubar */
};

static const struct setting_spec setting_specs[] = {
	{ "size", NULL, "thickness", NULL, NULL, NULL, SET_INT, 48, 24, 20,
	  256, 64, 3 },
	{ "opacity", NULL, "opacityMode", "adaptive",
	  "adaptive|translucent|opaque",
	  "must be adaptive, translucent or opaque", SET_STR, 0, 0, 0, 0, 0,
	  3 },
	{ "blur", NULL, "blurStrength", NULL, NULL,
	  "must be an integer from 0 to 15", SET_INT, 15, 15, 0, 15, 15, 3 },
	{ "noise", NULL, "noiseStrength", NULL, NULL,
	  "must be an integer from 0 to 14", SET_INT, 5, 5, 0, 14, 14, 3 },
	{ "floating", NULL, "floating", NULL, NULL, "must be 1 or 0", SET_BOOL,
	  1, 0, 0, 1, 1, 3 },
	{ "location", NULL, "location", "top", "top|bottom",
	  "must be top or bottom", SET_STR, 0, 0, 0, 0, 0, 1 },
	{ "contrast", NULL, "backgroundContrast", NULL, NULL,
	  "takes 1, 0, reset or CONTRAST INTENSITY SATURATION", SET_CONTRAST,
	  1, 1, 0, 1, 1, 3 },
	{ "shadow", NULL, "shadow", NULL, NULL, "must be 1 or 0", SET_BOOL, 1,
	  0, 0, 1, 1, 1 },
	{ "fullscreen-reveal", NULL, "fullscreenReveal", NULL, NULL,
	  "must be 1 or 0", SET_BOOL, 1, 0, 0, 1, 1, 1 },
	{ "font", NULL, "font", "", NULL, NULL, SET_FREE_STR, 0, 0, 0, 0, 0,
	  3 },
	{ "font-size", NULL, "fontSize", NULL, NULL,
	  "must be an integer from 8 to 32", SET_INT, 14, 14, 8, 32, 32, 3 },
	{ "theme-font", NULL, "useThemeFont", NULL, NULL, "must be 1 or 0",
	  SET_BOOL, 0, 0, 0, 1, 1, 3 },
	{ "tasks", "taskManager", "enabled", NULL, NULL, "must be 1 or 0",
	  SET_BOOL, 1, 0, 0, 1, 1, 1 },
	{ "tasks-spacing", "taskManager", "iconSpacing", NULL, NULL,
	  "must be an integer from 0 to 2", SET_INT, 0, 0, 0, 2, 2, 1 },
	{ "tasks-badges", "taskManager", "showBadges", NULL, NULL,
	  "must be 1 or 0", SET_BOOL, 1, 0, 0, 1, 1, 1 },
	{ "tasks-tooltips", "taskManager", "showToolTips", NULL, NULL,
	  "must be 1 or 0", SET_BOOL, 1, 0, 0, 1, 1, 1 },
	{ "tasks-current-desktop", "taskManager", "showOnlyCurrentDesktop",
	  NULL, NULL, "must be 1 or 0", SET_BOOL, 0, 0, 0, 1, 1, 1 },
	{ "tasks-minimized", "taskManager", "showOnlyMinimized", NULL, NULL,
	  "must be 1 or 0", SET_BOOL, 0, 0, 0, 1, 1, 1 },
	{ "tasks-middle-click", "taskManager", "middleClickAction",
	  "newInstance", "none|newInstance|close|toggleMinimized",
	  "must be none, newInstance, close or toggleMinimized", SET_STR, 0, 0,
	  0, 0, 0, 1 },
	{ "menu", "globalMenu", "enabled", NULL, NULL, "must be 1 or 0",
	  SET_BOOL, 1, 0, 0, 1, 1, 1 },
	{ "menu-compact", "globalMenu", "compactView", NULL, NULL,
	  "must be 1 or 0", SET_BOOL, 0, 0, 0, 1, 1, 1 },
	{ "tray", "systemTray", "enabled", NULL, NULL, "must be 1 or 0",
	  SET_BOOL, 1, 0, 0, 1, 1, 1 },
	{ "tray-spacing", "systemTray", "iconSpacing", NULL, NULL,
	  "must be an integer from 0 to 2", SET_INT, 2, 0, 0, 2, 2, 1 },
	{ "tray-scale", "systemTray", "scaleIconsToFit", NULL, NULL,
	  "must be 1 or 0", SET_BOOL, 0, 0, 0, 1, 1, 1 },
	{ "tray-reverse", "systemTray", "reverseIconOrder", NULL, NULL,
	  "must be 1 or 0", SET_BOOL, 0, 0, 0, 1, 1, 1 },
	{ "tray-show-all", "systemTray", "showAllItems", NULL, NULL,
	  "must be 1 or 0", SET_BOOL, 0, 0, 0, 1, 1, 1 }
};

static unsigned
sec_bit(const char *section)
{
	if (!section)
		return 0;
	if (!strcmp(section, "panel"))
		return 1;
	if (!strcmp(section, "menubar"))
		return 2;
	return 0;
}

static const struct setting_spec *
find_setting_spec(const char *section, const char *key)
{
	unsigned bit = sec_bit(section);
	size_t i;

	if (!bit || !key)
		return NULL;
	for (i = 0; i < LEN(setting_specs); i++)
		if ((setting_specs[i].secs & bit) &&
		    !strcmp(setting_specs[i].key, key))
			return &setting_specs[i];
	return NULL;
}

static int
in_choices(const char *cs, const char *v)
{
	size_t n = strlen(v);
	const char *p, *q;

	for (p = cs; p && *p; p = q ? q + 1 : NULL)
		if ((size_t)((q = strchr(p, '|')) ?
		                     q - p :
		                     (ptrdiff_t)strlen(p)) == n &&
		    !memcmp(p, v, n))
			return 1;
	return 0;
}

static int
cf_num_d(CFTypeRef v, double *out)
{
	return IS_T(v, Number) &&
	       CFNumberGetValue((CFNumberRef)v, kCFNumberDoubleType, out) &&
	       isfinite(*out);
}

static void
json_set_num(CFMutableDictionaryRef dict, const char *key, double val,
             int is_int)
{
	CFNumberRef n;
	long iv = (long)val;

	n = is_int ? CFNumberCreate(NULL, kCFNumberLongType, &iv) :
	             CFNumberCreate(NULL, kCFNumberDoubleType, &val);
	if (n) {
		mkd_json_set(dict, key, n);
		CFRelease(n);
	}
}

static void
json_del_key(CFMutableDictionaryRef dict, const char *key)
{
	CFStringRef k =
		CFStringCreateWithCString(NULL, key, kCFStringEncodingUTF8);

	if (k) {
		CFDictionaryRemoveValue(dict, k);
		CFRelease(k);
	}
}

int
mkd_setting_is_key(const char *section, const char *key)
{
	return find_setting_spec(section, key) != NULL;
}

static int
set_verr(char *err, size_t cap, const char *fmt, ...)
{
	va_list ap;

	if (err && cap) {
		va_start(ap, fmt);
		vsnprintf(err, cap, fmt, ap);
		va_end(ap);
	}
	return 2;
}

static int
setting_walk(CFMutableDictionaryRef target, const char *section, int argc,
             const char *const *argv, int *is_get_out, char *err, size_t cap)
{
	static const char *const ck[3] = { "contrast", "intensity",
	                                   "contrastSaturation" };
	int is_mb = section && !strcmp(section, "menubar");
	const char *help = is_mb ? " (see 'mkd -mh')" : " (see 'mkd -ph')";
	const char *opt = is_mb ? "-m" : "-p";
	const char *keys_msg =
		is_mb ? "or a menu-bar setting" : "or a panel setting";
	int i, all_keys = 1;

	if (err && cap)
		err[0] = '\0';
	if (!sec_bit(section) || argc <= 0 || !argv)
		return set_verr(err, cap, "%s takes 1, 0, -s %s%s", opt,
		                keys_msg, help);
	if (is_get_out) {
		for (i = 0; i < argc; i++)
			if (!find_setting_spec(section, argv[i]))
				all_keys = 0;
		if (all_keys) {
			*is_get_out = 1;
			return 0;
		}
		*is_get_out = 0;
	}
	i = 0;
	while (i < argc) {
		const char *k = argv[i], *v;
		const struct setting_spec *sp = find_setting_spec(section, k);
		long hi, iv = 0;
		double cv[3] = { 0 };
		int mode = -1, b = 0, j;

		if (!sp) {
			if (i == 0)
				return set_verr(err, cap,
				                "%s takes 1, 0, -s %s%s", opt,
				                keys_msg, help);
			return set_verr(err, cap, "unexpected argument '%s'%s",
			                k, help);
		}
		i++;
		if (i >= argc)
			return set_verr(err, cap, "missing value for %s %s%s",
			                section, k, help);
		if (sp->kind == SET_CONTRAST) {
			int rem = argc - i;
			int next_is_key =
				rem >= 2 &&
				find_setting_spec(section, argv[i + 1]);
			if (!next_is_key && rem >= 3 &&
			    !find_setting_spec(section, argv[i]) &&
			    !find_setting_spec(section, argv[i + 1]) &&
			    !find_setting_spec(section, argv[i + 2])) {
				for (j = 0; j < 3; j++)
					if (!mkd_parse_double_range(
						    argv[i + j], 0.0, 10.0, 0,
						    &cv[j]))
						return set_verr(
							err, cap,
							"%s contrast values "
							"must be numbers from "
							"0 to 10",
							section);
				if (target) {
					mkd_json_set_bool(target,
					                  "backgroundContrast",
					                  1);
					for (j = 0; j < 3; j++)
						json_set_num(target, ck[j],
						             cv[j], 0);
				}
				i += 3;
				continue;
			}
			if (!next_is_key && rem == 2 &&
			    !find_setting_spec(section, argv[i + 1]))
				return set_verr(err, cap, "%s contrast %s",
				                section, sp->err_msg);
		}
		v = argv[i++];
		hi = is_mb ? sp->hi_mb : sp->hi_panel;
		if (sp->kind == SET_INT) {
			CFMutableDictionaryRef dst =
				target && sp->sub ?
					mkd_json_ensure_dict(target, sp->sub) :
					target;
			if (!mkd_parse_int_range(v, sp->lo, hi, &iv))
				return sp->err_msg ?
				               set_verr(err, cap, "%s %s %s",
				                        section, k,
				                        sp->err_msg) :
				               set_verr(err, cap,
				                        "%s %s must be an "
				                        "integer from %ld to "
				                        "%ld",
				                        section, k, sp->lo,
				                        hi);
			if (dst)
				json_set_num(dst, sp->json, (double)iv, 1);
		} else if (sp->kind == SET_STR) {
			CFMutableDictionaryRef dst =
				target && sp->sub ?
					mkd_json_ensure_dict(target, sp->sub) :
					target;
			if (!in_choices(sp->choices, v))
				return set_verr(err, cap, "%s %s %s", section,
				                k, sp->err_msg);
			if (dst)
				mkd_json_set_str(dst, sp->json, v);
		} else if (sp->kind == SET_FREE_STR) {
			CFMutableDictionaryRef dst =
				target && sp->sub ?
					mkd_json_ensure_dict(target, sp->sub) :
					target;
			if (dst)
				mkd_json_set_str(dst, sp->json,
				                 !strcmp(v, "default") ? "" :
				                                         v);
		} else if (sp->kind == SET_BOOL) {
			CFMutableDictionaryRef dst =
				target && sp->sub ?
					mkd_json_ensure_dict(target, sp->sub) :
					target;
			if (!mkd_parse_toggle(v, &b))
				return set_verr(err, cap, "%s %s %s", section,
				                k, sp->err_msg);
			if (dst)
				mkd_json_set_bool(dst, sp->json, b);
		} else {
			if (!mkd_parse_toggle(v, &mode)) {
				if (!strcmp(v, "reset"))
					mode = 2;
				else
					return set_verr(err, cap, "%s %s %s",
					                section, k,
					                sp->err_msg);
			}
			if (target) {
				mkd_json_set_bool(target, "backgroundContrast",
				                  mode != 0);
				if (mode == 2)
					for (j = 0; j < 3; j++)
						json_del_key(target, ck[j]);
			}
		}
		if (i < argc && !find_setting_spec(section, argv[i]))
			return set_verr(err, cap, "unexpected argument '%s'%s",
			                argv[i], help);
	}
	return 0;
}

int
mkd_setting_validate(const char *section, int argc, const char *const *argv,
                     int *is_get_out, char *err, size_t cap)
{
	return setting_walk(NULL, section, argc, argv, is_get_out, err, cap);
}

int
mkd_setting_apply(CFMutableDictionaryRef target, const char *section, int argc,
                  const char *const *argv)
{
	if (!target || argc < 2)
		return 2;
	return setting_walk(target, section, argc, argv, NULL, NULL, 0);
}

static int
format_setting_spec(CFDictionaryRef dict, const char *section,
                    const struct setting_spec *sp, int with_key, char *buf,
                    size_t cap)
{
	static const char *const ck[3] = { "contrast", "intensity",
	                                   "contrastSaturation" };
	CFTypeRef src =
		sp->sub ? mkd_json_get(dict, sp->sub) : (CFTypeRef)dict;
	int is_mb = !strcmp(section, "menubar");
	int def_i = is_mb ? sp->def_mb : sp->def_panel;
	const char *pfx = with_key ? sp->key : "";
	const char *sep = with_key ? " " : "";
	char sb[128];
	double dv, cv[3];
	int on, n;

	if (sp->kind == SET_STR)
		n = snprintf(buf, cap, "%s%s%s\n", pfx, sep,
		             mkd_json_str(src, sp->json, sb, sizeof(sb)) ?
		                     sb :
		                     sp->def_s);
	else if (sp->kind == SET_FREE_STR)
		n = snprintf(buf, cap, "%s%s%s\n", pfx, sep,
		             mkd_json_str(src, sp->json, sb, sizeof(sb)) &&
		                             sb[0] ?
		                     sb :
		                     "default");
	else if (sp->kind == SET_BOOL)
		n = snprintf(buf, cap, "%s%s%d\n", pfx, sep,
		             mkd_json_bool(src, sp->json, def_i));
	else if (sp->kind == SET_CONTRAST) {
		on = mkd_json_bool(src, sp->json, def_i);
		if (on && cf_num_d(mkd_json_get(src, ck[0]), &cv[0]) &&
		    cf_num_d(mkd_json_get(src, ck[1]), &cv[1]) &&
		    cf_num_d(mkd_json_get(src, ck[2]), &cv[2]))
			n = snprintf(buf, cap, "%s%s%.6g %.6g %.6g\n", pfx,
			             sep, cv[0], cv[1], cv[2]);
		else
			n = snprintf(buf, cap, "%s%s%d\n", pfx, sep, on);
	} else {
		int iv = cf_num_d(mkd_json_get(src, sp->json), &dv) ?
		                 (int)lround(dv) :
		                 def_i;
		n = snprintf(buf, cap, "%s%s%d\n", pfx, sep, iv);
	}
	return n >= 0 && (size_t)n < cap ? n : -1;
}

int
mkd_setting_format(CFDictionaryRef dict, const char *section, const char *key,
                   char *buf, size_t cap)
{
	unsigned bit = sec_bit(section);
	const struct setting_spec *sp;
	size_t i, used = 0;
	int n;

	if (!dict || !bit || !key || !buf || !cap)
		return 1;
	if (!strcmp(key, "all")) {
		for (i = 0; i < LEN(setting_specs); i++) {
			if (!(setting_specs[i].secs & bit))
				continue;
			n = format_setting_spec(dict, section,
			                        &setting_specs[i], 1,
			                        buf + used, cap - used);
			if (n < 0)
				return 1;
			used += (size_t)n;
		}
		return 0;
	}
	sp = find_setting_spec(section, key);
	if (!sp)
		return 2;
	return format_setting_spec(dict, section, sp, 0, buf, cap) < 0 ? 1 : 0;
}

int
mkd_setting_read_file(const char *cfg_path, const char *root,
                      const char *section, const char *key, char *buf,
                      size_t cap)
{
	CFMutableDictionaryRef doc = NULL;
	int rc;

	if (!cfg_path || !*cfg_path || !sec_bit(section))
		return 1;
	if (mkd_json_load_dict(cfg_path, &doc, NULL, 0) < 0 || !doc)
		return 1;
	doc = mkd_config_resolve_section(doc, cfg_path, root, section);
	rc = mkd_setting_format(doc, section, key, buf, cap);
	CFRelease(doc);
	return rc;
}

int
mkd_setting_write_file(const char *cfg_path, const char *section, int argc,
                       const char *const *argv, char *err, size_t cap)
{
	CFMutableDictionaryRef doc = NULL, target;
	int wrap, rc;

	if (err && cap)
		err[0] = '\0';
	if (!cfg_path || !*cfg_path || !sec_bit(section))
		return 1;
	if ((rc = mkd_setting_validate(section, argc, argv, NULL, err, cap)))
		return rc;
	if (mkd_json_load_dict(cfg_path, &doc, err, cap) < 0 || !doc)
		return 1;
	wrap = mkd_ends(cfg_path, "/config.json", 0);
	if (wrap) {
		target = mkd_json_ensure_dict(doc, section);
		if (!target) {
			CFRelease(doc);
			return 1;
		}
	} else {
		target = doc;
	}
	rc = mkd_setting_apply(target, section, argc, argv);
	if (!rc) {
		rc = (wrap ? mkd_config_save_path(cfg_path, doc) :
		             mkd_json_save_file(cfg_path, doc)) == 0 ?
		             0 :
		             1;
		if (rc && err && cap && !err[0])
			snprintf(err, cap, "cannot save %s: %s", cfg_path,
			         strerror(errno));
	}
	CFRelease(doc);
	return rc;
}
