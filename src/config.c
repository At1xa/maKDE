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

static int
hex_byte(double x)
{
	int v = (int)lround(x * 255.0);
	return v < 0 ? 0 : v > 255 ? 255 : v;
}

static int
cf_to_hex_color(CFTypeRef v, char out[8])
{
	char buf[32];
	double c[3];
	CFIndex i;

	if (IS_T(v, String) &&
	    CFStringGetCString((CFStringRef)v, buf, sizeof(buf),
	                       kCFStringEncodingUTF8) &&
	    buf[0] == '#') {
		size_t l = strlen(buf);
		if (l == 7) {
			for (i = 1; i < 7; i++)
				if (!isxdigit((unsigned char)buf[i]))
					return 0;
			for (i = 1; i < 7; i++)
				buf[i] = (char)tolower((unsigned char)buf[i]);
			memcpy(out, buf, 8);
			return 1;
		}
		if (l == 4) {
			for (i = 1; i < 4; i++)
				if (!isxdigit((unsigned char)buf[i]))
					return 0;
			snprintf(out, 8, "#%c%c%c%c%c%c",
			         tolower((unsigned char)buf[1]),
			         tolower((unsigned char)buf[1]),
			         tolower((unsigned char)buf[2]),
			         tolower((unsigned char)buf[2]),
			         tolower((unsigned char)buf[3]),
			         tolower((unsigned char)buf[3]));
			return 1;
		}
		return 0;
	}
	if (!IS_T(v, Array) || CFArrayGetCount((CFArrayRef)v) != 3)
		return 0;
	for (i = 0; i < 3; i++) {
		CFTypeRef el = CFArrayGetValueAtIndex((CFArrayRef)v, i);
		if (!IS_T(el, Number) ||
		    !CFNumberGetValue((CFNumberRef)el, kCFNumberDoubleType,
		                      &c[i]) ||
		    !(c[i] >= 0.0 && c[i] <= 1.0))
			return 0;
	}
	snprintf(out, 8, "#%02x%02x%02x", hex_byte(c[0]), hex_byte(c[1]),
	         hex_byte(c[2]));
	return 1;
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
emit_kv_line(struct mkd_sb *out, int indent, const char *key,
             const char *val_raw, int comma)
{
	mkd_sb_addf(out, "%*s\"%s\": %s%s\n", indent, "", key, val_raw,
	            comma ? "," : "");
}

static void
emit_str_opt(struct mkd_sb *out, int indent, CFTypeRef dict, const char *key,
             const char *def, int comma)
{
	struct mkd_sb vb = { 0 };
	char buf[1024];
	const char *use = def ? def : "";
	CFTypeRef v = mkd_json_get(dict, key);

	if (IS_T(v, String) &&
	    CFStringGetCString((CFStringRef)v, buf, sizeof(buf),
	                       kCFStringEncodingUTF8))
		use = buf;
	sb_cstr_json(use, &vb);
	emit_kv_line(out, indent, key, vb.data ? vb.data : "\"\"", comma);
	mkd_sb_free(&vb);
}

static void
emit_bool_opt(struct mkd_sb *out, int indent, CFTypeRef dict, const char *key,
              int def, int comma)
{
	int val = mkd_json_bool(dict, key, def);
	emit_kv_line(out, indent, key, val ? "true" : "false", comma);
}

static void
emit_num_opt(struct mkd_sb *out, int indent, CFTypeRef dict, const char *key,
             double def, int nullable, int comma)
{
	CFTypeRef v = mkd_json_get(dict, key);
	double num = def;
	char buf[64];

	if (IS_T(v, Number) &&
	    CFNumberGetValue((CFNumberRef)v, kCFNumberDoubleType, &num)) {
		snprintf(buf, sizeof(buf), "%.16g", num);
		emit_kv_line(out, indent, key, buf, comma);
	} else if (nullable) {
		emit_kv_line(out, indent, key, "null", comma);
	} else {
		snprintf(buf, sizeof(buf), "%.16g", def);
		emit_kv_line(out, indent, key, buf, comma);
	}
}

static void
emit_color_opt(struct mkd_sb *out, int indent, CFTypeRef dict, const char *key,
               const char *def_hex, int comma)
{
	char hex[8], quoted[12];
	CFTypeRef v = mkd_json_get(dict, key);

	if (!cf_to_hex_color(v, hex))
		snprintf(hex, sizeof(hex), "%s", def_hex);
	snprintf(quoted, sizeof(quoted), "\"%s\"", hex);
	emit_kv_line(out, indent, key, quoted, comma);
}

static int
key_in_list(const char *k, const char *const *list, size_t n)
{
	size_t i;

	for (i = 0; i < n; i++)
		if (!strcmp(k, list[i]))
			return 1;
	return 0;
}

static size_t
count_extra_keys(CFTypeRef dict, const char *const *known, size_t nknown)
{
	CFIndex i, n;
	CFStringRef *ks;
	size_t extra = 0;
	char kb[256];

	if (!IS_T(dict, Dictionary))
		return 0;
	n = CFDictionaryGetCount((CFDictionaryRef)dict);
	if (!n)
		return 0;
	ks = emalloc((size_t)n * sizeof(*ks));
	CFDictionaryGetKeysAndValues((CFDictionaryRef)dict, (const void **)ks,
	                             NULL);
	for (i = 0; i < n; i++)
		if (CFStringGetCString(ks[i], kb, sizeof(kb),
		                       kCFStringEncodingUTF8) &&
		    !key_in_list(kb, known, nknown))
			extra++;
	free(ks);
	return extra;
}

static void
emit_extra_keys(struct mkd_sb *out, int indent, CFTypeRef dict,
                const char *const *known, size_t nknown, int trailing_comma)
{
	CFIndex i, n;
	CFStringRef *ks;
	size_t seen = 0, total;
	char kb[256];

	total = count_extra_keys(dict, known, nknown);
	if (!total)
		return;
	n = CFDictionaryGetCount((CFDictionaryRef)dict);
	ks = emalloc((size_t)n * sizeof(*ks));
	CFDictionaryGetKeysAndValues((CFDictionaryRef)dict, (const void **)ks,
	                             NULL);
	qsort(ks, (size_t)n, sizeof(*ks), cfstr_cmp);
	for (i = 0; i < n; i++) {
		if (!CFStringGetCString(ks[i], kb, sizeof(kb),
		                        kCFStringEncodingUTF8) ||
		    key_in_list(kb, known, nknown))
			continue;
		seen++;
		mkd_sb_addf(out, "%*s", indent, "");
		jenc_str(ks[i], out);
		mkd_sb_adds(out, ": ");
		mkd_json_encode(
			CFDictionaryGetValue((CFDictionaryRef)dict, ks[i]),
			out, indent);
		mkd_sb_adds(out,
		            (seen < total || trailing_comma) ? ",\n" : "\n");
	}
	free(ks);
}

static void
emit_dict_opt(struct mkd_sb *out, int indent, CFTypeRef dict, const char *key,
              int comma)
{
	CFTypeRef sub = mkd_json_get(dict, key);

	if (!IS_T(sub, Dictionary) ||
	    !CFDictionaryGetCount((CFDictionaryRef)sub)) {
		mkd_sb_addf(out, "%*s\"%s\": {}%s\n", indent, "", key,
		            comma ? "," : "");
		return;
	}
	mkd_sb_addf(out, "%*s\"%s\": ", indent, "", key);
	mkd_json_encode(sub, out, indent);
	mkd_sb_adds(out, comma ? ",\n" : "\n");
}

static void
emit_toggle_sub(struct mkd_sb *out, int indent, CFTypeRef parent,
                const char *key, int def_on, int comma)
{
	static const char *const k_en[] = { "enabled" };
	CFTypeRef sub = mkd_json_get(parent, key);
	size_t extra = count_extra_keys(sub, k_en, 1);

	mkd_sb_addf(out, "%*s\"%s\": {\n", indent, "", key);
	emit_bool_opt(out, indent + 2, sub, "enabled", def_on, extra > 0);
	emit_extra_keys(out, indent + 2, sub, k_en, 1, 0);
	mkd_sb_addf(out, "%*s}%s\n", indent, "", comma ? "," : "");
}

static void
format_config(CFDictionaryRef cfg, struct mkd_sb *out)
{
	static const char *const root_known[] = { "theme",   "panel",
	                                          "menubar", "dock",
	                                          "finder",  "windowButtons",
	                                          "icons",   "modules" };
	static const char *const panel_known[] = { "enabled",
	                                           "location",
	                                           "thickness",
	                                           "floating",
	                                           "lengthMode",
	                                           "alignment",
	                                           "offset",
	                                           "minLength",
	                                           "maxLength",
	                                           "opacityMode",
	                                           "blurStrength",
	                                           "noiseStrength",
	                                           "backgroundContrast",
	                                           "contrast",
	                                           "intensity",
	                                           "contrastSaturation",
	                                           "shadow",
	                                           "font",
	                                           "useThemeFont",
	                                           "fontSize",
	                                           "clock",
	                                           "fullscreenReveal",
	                                           "customViews",
	                                           "dockTilePlugins",
	                                           "background",
	                                           "text",
	                                           "selection",
	                                           "selectionText",
	                                           "backgroundOwner",
	                                           "integrated" };
	static const char *const mb_known[] = { "enabled",
	                                        "thickness",
	                                        "floating",
	                                        "opacityMode",
	                                        "blurStrength",
	                                        "noiseStrength",
	                                        "backgroundContrast",
	                                        "font",
	                                        "useThemeFont",
	                                        "fontSize",
	                                        "background",
	                                        "text",
	                                        "selection",
	                                        "selectionText",
	                                        "alignment",
	                                        "clock",
	                                        "customViews",
	                                        "integrated",
	                                        "lengthMode",
	                                        "location" };
	static const char *const dock_known[] = { "background", "finderIcon",
	                                          "trashIcon" };
	static const char *const finder_known[] = { "preferences",
	                                            "folderPreviews" };
	static const char *const icons_known[] = { "enabled", "places",
	                                           "apps" };
	CFTypeRef panel = mkd_json_get(cfg, "panel");
	CFTypeRef mb = mkd_json_get(cfg, "menubar");
	CFTypeRef dock = mkd_json_get(cfg, "dock");
	CFTypeRef finder = mkd_json_get(cfg, "finder");
	CFTypeRef icons = mkd_json_get(cfg, "icons");
	size_t panel_extra =
		count_extra_keys(panel, panel_known,
		                 sizeof(panel_known) / sizeof(*panel_known));
	size_t mb_extra = count_extra_keys(
		mb, mb_known, sizeof(mb_known) / sizeof(*mb_known));
	size_t dock_extra = count_extra_keys(
		dock, dock_known, sizeof(dock_known) / sizeof(*dock_known));
	size_t finder_extra =
		count_extra_keys(finder, finder_known,
		                 sizeof(finder_known) / sizeof(*finder_known));
	size_t icons_extra =
		count_extra_keys(icons, icons_known,
		                 sizeof(icons_known) / sizeof(*icons_known));
	size_t root_extra = count_extra_keys(
		cfg, root_known, sizeof(root_known) / sizeof(*root_known));

	mkd_sb_adds(out, "{\n");
	emit_str_opt(out, 2, cfg, "theme", "oxygen", 1);

	mkd_sb_adds(out, "  \"panel\": {\n");
	emit_bool_opt(out, 4, panel, "enabled", 1, 1);
	emit_str_opt(out, 4, panel, "location", "top", 1);
	emit_num_opt(out, 4, panel, "thickness", 48, 0, 1);
	emit_bool_opt(out, 4, panel, "floating", 1, 1);
	emit_str_opt(out, 4, panel, "lengthMode", "fill", 1);
	emit_str_opt(out, 4, panel, "alignment", "center", 1);
	emit_num_opt(out, 4, panel, "offset", 0, 0, 1);
	emit_num_opt(out, 4, panel, "minLength", 0, 0, 1);
	emit_num_opt(out, 4, panel, "maxLength", 0, 0, 1);
	emit_str_opt(out, 4, panel, "opacityMode", "adaptive", 1);
	emit_num_opt(out, 4, panel, "blurStrength", 15, 0, 1);
	emit_num_opt(out, 4, panel, "noiseStrength", 5, 0, 1);
	emit_bool_opt(out, 4, panel, "backgroundContrast", 1, 1);
	emit_num_opt(out, 4, panel, "contrast", 0, 1, 1);
	emit_num_opt(out, 4, panel, "intensity", 0, 1, 1);
	emit_num_opt(out, 4, panel, "contrastSaturation", 0, 1, 1);
	emit_bool_opt(out, 4, panel, "shadow", 1, 1);
	emit_str_opt(out, 4, panel, "font", "", 1);
	emit_bool_opt(out, 4, panel, "useThemeFont", 0, 1);
	emit_num_opt(out, 4, panel, "fontSize", 14, 0, 1);
	if (IS_T(mkd_json_get(panel, "clock"), Dictionary))
		emit_dict_opt(out, 4, panel, "clock", 1);
	else
		emit_bool_opt(out, 4, panel, "clock", 0, 1);
	emit_bool_opt(out, 4, panel, "fullscreenReveal", 1, 1);
	emit_bool_opt(out, 4, panel, "customViews", 1, 1);
	emit_bool_opt(out, 4, panel, "dockTilePlugins", 1, 1);
	emit_color_opt(out, 4, panel, "background", "#292e33", 1);
	emit_color_opt(out, 4, panel, "text", "#e6e7e8", 1);
	emit_color_opt(out, 4, panel, "selection", "#386699", 1);
	emit_color_opt(out, 4, panel, "selectionText", "#e6e7e8",
	               panel_extra > 0);
	emit_extra_keys(out, 4, panel, panel_known,
	                sizeof(panel_known) / sizeof(*panel_known), 0);
	mkd_sb_adds(out, "  },\n");

	mkd_sb_adds(out, "  \"menubar\": {\n");
	emit_bool_opt(out, 4, mb, "enabled", 0, 1);
	emit_num_opt(out, 4, mb, "thickness", 24, 0, 1);
	emit_bool_opt(out, 4, mb, "floating", 0, 1);
	emit_str_opt(out, 4, mb, "opacityMode", "adaptive", 1);
	emit_num_opt(out, 4, mb, "blurStrength", 15, 0, 1);
	emit_num_opt(out, 4, mb, "noiseStrength", 5, 0, 1);
	emit_bool_opt(out, 4, mb, "backgroundContrast", 1, 1);
	emit_str_opt(out, 4, mb, "font", "", 1);
	emit_bool_opt(out, 4, mb, "useThemeFont", 0, 1);
	emit_num_opt(out, 4, mb, "fontSize", 14, 0, 1);
	emit_color_opt(out, 4, mb, "background", "#292e33", 1);
	emit_color_opt(out, 4, mb, "text", "#f2f2f2", 1);
	emit_color_opt(out, 4, mb, "selection", "#386699", mb_extra > 0);
	emit_extra_keys(out, 4, mb, mb_known,
	                sizeof(mb_known) / sizeof(*mb_known), 0);
	mkd_sb_adds(out, "  },\n");

	mkd_sb_adds(out, "  \"dock\": {\n");
	emit_toggle_sub(out, 4, dock, "background", 0, 1);
	emit_toggle_sub(out, 4, dock, "finderIcon", 0, 1);
	emit_toggle_sub(out, 4, dock, "trashIcon", 0, dock_extra > 0);
	emit_extra_keys(out, 4, dock, dock_known,
	                sizeof(dock_known) / sizeof(*dock_known), 0);
	mkd_sb_adds(out, "  },\n");

	mkd_sb_adds(out, "  \"finder\": {\n");
	emit_toggle_sub(out, 4, finder, "preferences", 1, 1);
	emit_toggle_sub(out, 4, finder, "folderPreviews", 1, finder_extra > 0);
	emit_extra_keys(out, 4, finder, finder_known,
	                sizeof(finder_known) / sizeof(*finder_known), 0);
	mkd_sb_adds(out, "  },\n");

	emit_toggle_sub(out, 2, cfg, "windowButtons", 1, 1);

	mkd_sb_adds(out, "  \"icons\": {\n");
	emit_bool_opt(out, 4, icons, "enabled", 0, 1);
	emit_dict_opt(out, 4, icons, "places", 1);
	emit_dict_opt(out, 4, icons, "apps", icons_extra > 0);
	emit_extra_keys(out, 4, icons, icons_known,
	                sizeof(icons_known) / sizeof(*icons_known), 0);
	mkd_sb_adds(out, root_extra > 0 ? "  },\n" : "  }\n");

	emit_extra_keys(out, 2, cfg, root_known,
	                sizeof(root_known) / sizeof(*root_known), 0);
	mkd_sb_adds(out, "}\n");
}

int
mkd_config_save_path(const char *path, CFDictionaryRef cfg)
{
	char dir[PATH_MAX];
	struct mkd_sb sb = { 0 };
	int rc;

	if (!path || !*path || !cfg)
		return -1;
	snprintf(dir, sizeof(dir), "%s", path);
	if (mkd_parent_dir(dir) && mkd_mkdir_p(dir) < 0)
		return -1;
	format_config(cfg, &sb);
	rc = sb.data ? mkd_write_atomic(path, sb.data, sb.len, 0644) : -1;
	mkd_sb_free(&sb);
	return rc;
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
