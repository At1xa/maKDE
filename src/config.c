/* Unified JSON configuration (~/.config/makde/config.json) and theme
 * definitions (~/.config/makde/themes/<name>.json). */
#define _DARWIN_C_SOURCE
#include <CoreFoundation/CoreFoundation.h>
#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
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
jenc_str(CFStringRef s, struct mkd_sb *o)
{
	static const char ec[] = "\"\\\b\f\n\r\t", ev[] = "\"\\bfnrt";
	CFIndex n = CFStringGetLength(s) * 4 + 1;
	char *b = emalloc((size_t)n), *p;
	const char *e;

	if (!CFStringGetCString(s, b, n, kCFStringEncodingUTF8))
		*b = '\0';
	mkd_sb_addc(o, '"');
	for (p = b; *p; p++) {
		if ((e = strchr(ec, *p)))
			mkd_sb_addf(o, "\\%c", ev[e - ec]);
		else if ((unsigned char)*p < 0x20)
			mkd_sb_addf(o, "\\u%04x", (unsigned char)*p);
		else
			mkd_sb_addc(o, *p);
	}
	mkd_sb_addc(o, '"');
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

int
mkd_config_file(const char *settings, char *out, size_t cap)
{
	int n;

	if (!settings || !*settings || !strcmp(settings, "/.config/makde") ||
	    !out || !cap)
		return 0;
	n = snprintf(out, cap, "%s/config.json", settings);
	return n > 0 && (size_t)n < cap;
}

int
mkd_theme_dir(const char *settings, char *out, size_t cap)
{
	int n;

	if (!settings || !*settings || !strcmp(settings, "/.config/makde") ||
	    !out || !cap)
		return 0;
	n = snprintf(out, cap, "%s/themes", settings);
	return n > 0 && (size_t)n < cap;
}

int
mkd_theme_file(const char *settings, const char *name, char *out, size_t cap)
{
	char slug[256];
	size_t i = 0;
	const char *p;
	int n;

	if (!settings || !*settings || !strcmp(settings, "/.config/makde") ||
	    !name || !*name || !out || !cap)
		return 0;
	for (p = name; *p && i + 1 < sizeof(slug); p++) {
		unsigned char c = (unsigned char)*p;
		slug[i++] = isalnum(c) || c == '.' || c == '_' || c == '-' ?
		                    (char)c :
		                    '-';
	}
	slug[i] = '\0';
	if (!slug[0] || !strcmp(slug, ".") || !strcmp(slug, ".."))
		return 0;
	n = snprintf(out, cap, "%s/themes/%s.json", settings, slug);
	return n > 0 && (size_t)n < cap;
}

int
mkd_json_load_dict(const char *path, CFMutableDictionaryRef *out, char *err,
                   size_t err_cap)
{
	char *raw;
	struct stat sb;
	CFTypeRef parsed;

	if (err && err_cap)
		err[0] = '\0';
	if (!path || !*path || !out)
		return -1;
	raw = read_text(path);
	if (!raw) {
		int er = errno;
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
	if (!stat(path, &sb) && S_ISREG(sb.st_mode) &&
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

int
mkd_json_save_file(const char *path, CFTypeRef value)
{
	char dir[PATH_MAX];
	struct mkd_sb sb = { 0 };
	int rc;

	if (!path || !*path || !value)
		return -1;
	snprintf(dir, sizeof(dir), "%s", path);
	if (mkd_parent_dir(dir) && mkd_mkdir_p(dir) < 0)
		return -1;
	mkd_json_encode(value, &sb, 0);
	mkd_sb_addc(&sb, '\n');
	rc = sb.data ? mkd_write_atomic(path, sb.data, sb.len, 0644) : -1;
	mkd_sb_free(&sb);
	return rc;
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
mkd_config_save(const char *settings, CFDictionaryRef cfg)
{
	char path[PATH_MAX];

	if (!mkd_config_file(settings, path, sizeof(path)))
		return -1;
	return mkd_json_save_file(path, cfg);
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
	CFTypeRef cur;
	int rc;

	if (mkd_config_load(settings, &cfg, NULL, 0) < 0 || !cfg)
		return -1;
	cur = mkd_json_get(cfg, "icons");
	if (IS_T(cur, Dictionary)) {
		icons = (CFMutableDictionaryRef)cur;
	} else {
		icons = CFDictionaryCreateMutable(
			NULL, 0, &kCFTypeDictionaryKeyCallBacks,
			&kCFTypeDictionaryValueCallBacks);
		if (!icons) {
			CFRelease(cfg);
			return -1;
		}
		mkd_json_set(cfg, "icons", icons);
		CFRelease(icons);
	}
	mkd_json_set_bool(icons, "enabled", enabled);
	rc = mkd_config_save(settings, cfg);
	CFRelease(cfg);
	return rc;
}
