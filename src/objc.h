/*
 * Requires CoreFoundation/CoreFoundation.h, objc/message.h, objc/runtime.h,
 * string.h;
 * CoreGraphics/CGGeometry.h for rect helpers.
 *
 * Objective-C from C. A runtime image that uses Objective-C syntax carries
 * __objc_imageinfo and selector references, and dyld never unloads it; the
 * same calls made through objc_msgSend with registered selectors leave the
 * image unloadable. Each macro casts objc_msgSend to the exact prototype:
 * arm64 passes variadic arguments differently from fixed ones, and its
 * objc_msgSend also returns structures.
 *
 * Memory is manual: MSG results follow Cocoa's naming rules, so alloc, new,
 * copy and mutableCopy return owned references and everything else is
 * autoreleased or borrowed.
 */
/*
 * Register a literal selector once per call site. A plain static pointer in
 * .bss carries no __objc_imageinfo or __objc_selrefs section, so injected
 * images remain unloadable; selectors stay valid for the life of the process.
 */
#define MKD_SEL(s)                                                    \
        ({                                                             \
                static SEL mkd_sel_;                                  \
                SEL mkd_sel_v_ =                                      \
                        __atomic_load_n(&mkd_sel_, __ATOMIC_RELAXED); \
                if (__builtin_expect(!mkd_sel_v_, 0)) {               \
                        mkd_sel_v_ = sel_registerName("" s);          \
                        __atomic_store_n(&mkd_sel_, mkd_sel_v_,      \
                                         __ATOMIC_RELAXED);            \
                }                                                      \
                mkd_sel_v_;                                           \
        })
#define MSG_SEL(R, o, s) ((R (*)(id, SEL))objc_msgSend)((id)(o), (s))
#define MSG1_SEL(R, o, s, T1, a1) \
        ((R (*)(id, SEL, T1))objc_msgSend)((id)(o), (s), (a1))
#define MSG2_SEL(R, o, s, T1, a1, T2, a2) \
        ((R (*)(id, SEL, T1, T2))objc_msgSend)((id)(o), (s), (a1), (a2))
#define MSG3_SEL(R, o, s, T1, a1, T2, a2, T3, a3)                            \
        ((R (*)(id, SEL, T1, T2, T3))objc_msgSend)((id)(o), (s), (a1), (a2), \
                                                   (a3))
#define MSG4_SEL(R, o, s, T1, a1, T2, a2, T3, a3, T4, a4)                  \
        ((R (*)(id, SEL, T1, T2, T3, T4))objc_msgSend)((id)(o), (s), (a1), \
                                                       (a2), (a3), (a4))
#define MSG(R, o, s) MSG_SEL(R, (o), MKD_SEL(s))
#define MSG1(R, o, s, T1, a1) MSG1_SEL(R, (o), MKD_SEL(s), T1, (a1))
#define MSG2(R, o, s, T1, a1, T2, a2) \
        MSG2_SEL(R, (o), MKD_SEL(s), T1, (a1), T2, (a2))
#define MSG3(R, o, s, T1, a1, T2, a2, T3, a3) \
        MSG3_SEL(R, (o), MKD_SEL(s), T1, (a1), T2, (a2), T3, (a3))
#define MSG4(R, o, s, T1, a1, T2, a2, T3, a3, T4, a4) \
        MSG4_SEL(R, (o), MKD_SEL(s), T1, (a1), T2, (a2), T3, (a3), T4, (a4))
#define MSG5(R, o, s, T1, a1, T2, a2, T3, a3, T4, a4, T5, a5) \
        ((R (*)(id, SEL, T1, T2, T3, T4, T5))objc_msgSend)(   \
                (id)(o), MKD_SEL(s), (a1), (a2), (a3), (a4), (a5))
#define MSG6(R, o, s, T1, a1, T2, a2, T3, a3, T4, a4, T5, a5, T6, a6) \
        ((R (*)(id, SEL, T1, T2, T3, T4, T5, T6))objc_msgSend)(       \
                (id)(o), MKD_SEL(s), (a1), (a2), (a3), (a4), (a5), (a6))
#if defined(__OBJC__) && __has_feature(objc_arc)
#define MKD_CLS_PTR_(c) ((__bridge void *)(c))
#define MKD_CLS_ID_(p) ((__bridge id)(p))
#else
#define MKD_CLS_PTR_(c) ((void *)(c))
#define MKD_CLS_ID_(p) ((id)(p))
#endif
/*
 * Cache literal class lookups once per call site. A plain static void * in
 * .bss carries no __objc_imageinfo or __objc_classrefs section, so injected
 * images stay unloadable. Only non-nil classes are cached so late-loaded
 * frameworks still resolve.
 */
#define CLS(name)                                                             \
        ({                                                                    \
                void *mkd_cls_v_;                                             \
                if (!__builtin_types_compatible_p(__typeof__(name),           \
                                                  char *) &&                  \
                    !__builtin_types_compatible_p(__typeof__(name),           \
                                                  const char *) &&            \
                    __builtin_constant_p((name)[0])) {                        \
                        static void *mkd_cls_;                                \
                        mkd_cls_v_ =                                          \
                                __atomic_load_n(&mkd_cls_, __ATOMIC_RELAXED); \
                        if (__builtin_expect(!mkd_cls_v_, 0)) {               \
                                mkd_cls_v_ =                                  \
                                        MKD_CLS_PTR_(objc_getClass(name));    \
                                if (mkd_cls_v_)                               \
                                        __atomic_store_n(&mkd_cls_,           \
                                                         mkd_cls_v_,          \
                                                         __ATOMIC_RELAXED);   \
                        }                                                     \
                } else {                                                      \
                        mkd_cls_v_ = MKD_CLS_PTR_(objc_getClass(name));       \
                }                                                             \
                MKD_CLS_ID_(mkd_cls_v_);                                      \
        })
#define MID(o, s) MSG(id, (o), s)
#define MV(o, s) MSG(void, (o), s)
#define MV1(o, s, T1, a1) MSG1(void, (o), s, T1, (a1))
#define MV2(o, s, T1, a1, T2, a2) MSG2(void, (o), s, T1, (a1), T2, (a2))
#define MC(c, s) MSG(id, CLS(c), s)
#define MB(o, s) MSG(BOOL, (o), s)
#define ML(o, s) MSG(long, (o), s)
#define MD(o, s) MSG(double, (o), s)
#define MRECT(o, s) MSG(CGRect, (o), s)
#define MSUPER(R, o, sup, s)                                  \
        ((R (*)(struct objc_super *, SEL))objc_msgSendSuper)( \
                &(struct objc_super){ (id)(o), (Class)(sup) }, (s))
#define MSUPER1(R, o, sup, s, T1, a1)                             \
        ((R (*)(struct objc_super *, SEL, T1))objc_msgSendSuper)( \
                &(struct objc_super){ (id)(o), (Class)(sup) }, (s), (a1))

/*
 * An object field or parameter shared with Objective-C callers: typed and
 * unowned for them, a plain id the C module retains and releases by hand.
 */
#if defined(__OBJC__) && __has_feature(objc_arc)
#define OBJ(T) T *__unsafe_unretained
#elif defined(__OBJC__)
#define OBJ(T) T *
#else
#define OBJ(T) id
#endif
#ifdef __OBJC__
#define ARG(T) T *
#else
#define ARG(T) id
#endif

/* Exported by libobjc; unlike objc_loadWeak it leaves no autoreleased
 * reference behind, as an ARC __weak read does not. */
id objc_loadWeakRetained(id *location);
void *objc_autoreleasePoolPush(void);
void objc_autoreleasePoolPop(void *pool);

/* Runs work(context); nonzero when it threw (objc-try.S, linked into
 * each module that calls it). */
__attribute__((visibility("hidden"))) int mkd_try(void (*work)(void *),
                                                   void *context);
__attribute__((visibility("hidden"))) int
mkd_try_catch(void (*fn)(void *), void *ctx,
               void (*on_catch)(id exc, void *ctx));

#if !__has_feature(objc_arc)
id objc_initWeak(id *location, id val);
void objc_destroyWeak(id *location);
void *_Block_copy(const void *block);
void _Block_release(const void *block);

/*
 * A string Cocoa may keep: constant CFSTR literals live in this image and
 * would dangle in caches once it unloads. Autoreleased.
 */
static inline id
mkd_string(const char *s)
{
	return ((id (*)(id, SEL))objc_msgSend)(
		(id)CFStringCreateWithCString(NULL, s, kCFStringEncodingUTF8),
		MKD_SEL("autorelease"));
}
#define STR(s) mkd_string(s)

static inline void
mkd_raise(id name, const char *reason)
{
	MV(MSG3(id, CLS("NSException"), "exceptionWithName:reason:userInfo:",
	        id, name, id, STR(reason), id, 0),
	   "raise");
}

static inline void
mkd_rel(id o)
{
	if (o)
		CFRelease(o);
}
static inline void
mkd_releasing(id *object)
{
	mkd_rel(*object);
}
static inline void
mkd_assign(void *field, id value)
{
	id *slot = (id *)field;
	if (value)
		CFRetain(value);
	if (*slot)
		CFRelease(*slot);
	*slot = value;
}
static inline void
mkd_assign_copy(void *field, id value)
{
	id copy = value ? MID(value, "copy") : 0;
	mkd_assign(field, copy);
	mkd_rel(copy);
}
static inline void
mkd_assign_block(void *field, const void *block)
{
	void **slot = (void **)field;
	void *copy = block ? _Block_copy(block) : NULL;
	if (*slot)
		_Block_release(*slot);
	*slot = copy;
}
#define mkd_dict() MC("NSMutableDictionary", "dictionary")
#define mkd_arr() MC("NSMutableArray", "array")
static inline id
mkd_get_key(id d, CFStringRef k)
{
	return d ? MSG1(id, d, "objectForKey:", id, (id)k) : 0;
}
/* A lookup does not keep its key beyond the call. */
#define mkd_get(dictionary, key) mkd_get_key((dictionary), CFSTR(key))
static inline id
mkd_get_string(id d, const char *k)
{
	CFStringRef key;
	id value;

	if (!d || !(key = CFStringCreateWithCString(NULL, k, kCFStringEncodingUTF8)))
		return 0;
	value = mkd_get_key(d, key);
	CFRelease(key);
	return value;
}
#define mkd_put(d, k, v) MV2((d), "setObject:forKey:", id, (v), id, STR(k))
#define mkd_set(m, k, v) MV2((m), "setObject:forKey:", id, (v), id, (k))
#define mkd_del(m, k) MV1((m), "removeObjectForKey:", id, (k))
#define mkd_add(a, o) MV1((a), "addObject:", id, (o))
static inline int
mkd_has(id c, id o)
{
	return c && MSG1(BOOL, c, "containsObject:", id, o);
}
static inline unsigned long
mkd_count(id c)
{
	return c ? MSG(unsigned long, c, "count") : 0;
}
#define mkd_at(a, i) \
        MSG1(id, (a), "objectAtIndex:", unsigned long, (unsigned long)(i))
#define mkd_kind(o, n)                                                      \
        ({                                                                  \
                id mkd_kind_o_ = (o);                                       \
                mkd_kind_o_ ? MSG1(BOOL, mkd_kind_o_, "isKindOfClass:", id, \
                                   CLS(n)) :                                \
                              0;                                            \
        })
static inline int
mkd_eq(id a, id b)
{
	return a && MSG1(BOOL, a, "isEqual:", id, b);
}
/* Like a lookup, a comparison keeps no reference to the literal. */
#define mkd_eqs(a, s) mkd_eq((a), (id)CFSTR(s))
/* Compare a string object with UTF-8 text without creating an object. */
static inline int
mkd_eq_cstr(id a, const char *s)
{
	char buf[256];
	const char *p;
	size_t n;

	if (!a || !s || CFGetTypeID((CFTypeRef)a) != CFStringGetTypeID())
		return 0;
	if ((p = CFStringGetCStringPtr((CFStringRef)a, kCFStringEncodingUTF8)))
		return !strcmp(p, s);
	n = strlen(s);
	if (n >= sizeof(buf)) {
		CFStringRef cs = CFStringCreateWithCString(
			NULL, s, kCFStringEncodingUTF8);
		int eq = cs && mkd_eq(a, (id)cs);
		if (cs)
			CFRelease(cs);
		return eq;
	}
	return CFStringGetCString((CFStringRef)a, buf, (CFIndex)n + 1,
	                          kCFStringEncodingUTF8) &&
	       !strcmp(buf, s);
}
static inline id
mkd_copy(id o)
{
	return o ? MID(o, "copy") : 0;
}
static inline id
mkd_ar(id o)
{
	return o ? MID(o, "autorelease") : 0;
}
static inline const char *
mkd_utf8(id s)
{
	return s ? MSG(const char *, s, "UTF8String") : "";
}
static inline const char *
mkd_cstr(id s)
{
	return s ? MSG(const char *, s, "UTF8String") : NULL;
}
static inline unsigned long
mkd_length(id s)
{
	return s ? MSG(unsigned long, s, "length") : 0;
}
static inline int
mkd_flag(id v)
{
	return v && MB(v, "boolValue");
}
static inline double
mkd_double(id v)
{
	return v ? MD(v, "doubleValue") : 0;
}
static inline long
mkd_int(id v)
{
	return v ? ML(v, "integerValue") : 0;
}
static inline unsigned long long
mkd_u64v(id v)
{
	return v ? MSG(unsigned long long, v, "unsignedLongLongValue") : 0;
}
static inline id
mkd_ns_utf8(id s)
{
	return s ? MSG1(id, s, "dataUsingEncoding:", unsigned long, 4UL) : 0;
}
static inline const char *
mkd_fsrep(id s)
{
	return s ? MSG(const char *, s, "fileSystemRepresentation") : NULL;
}
static inline id
mkd_path_join(id a, const char *b)
{
	return a ? MSG1(id, a, "stringByAppendingPathComponent:", id, STR(b)) :
	           0;
}
#define mkd_number(v) \
        MSG1(id, CLS("NSNumber"), "numberWithDouble:", double, (double)(v))
#define mkd_integer(v) \
        MSG1(id, CLS("NSNumber"), "numberWithLong:", long, (long)(v))
#define mkd_num_u(v)                                                       \
        MSG1(id, CLS("NSNumber"), "numberWithUnsignedLong:", unsigned long, \
             (unsigned long)(v))
#define mkd_u64(n)                                             \
        MSG1(id, CLS("NSNumber"),                               \
             "numberWithUnsignedLongLong:", unsigned long long, \
             (unsigned long long)(n))
#define mkd_boolean(v) \
        MSG1(id, CLS("NSNumber"), "numberWithBool:", BOOL, (v) != 0)
#define mkd_uptime() MD(MC("NSProcessInfo", "processInfo"), "systemUptime")
#define mkd_mainthread() ((int)MB(CLS("NSThread"), "isMainThread"))
#ifdef DISPATCH_API_VERSION
static inline void
mkd_cancel_source(dispatch_source_t *slot)
{
	if (*slot) {
		dispatch_source_cancel(*slot);
		dispatch_release(*slot);
		*slot = NULL;
	}
}
#endif
static inline int
mkd_responds_sel(id o, SEL s)
{
	return o && s && MSG1(BOOL, o, "respondsToSelector:", SEL, s);
}
#define mkd_responds(o, s) mkd_responds_sel((o), MKD_SEL(s))
static inline id
mkd_map_keys(id m)
{
	return m ? MID(MID(m, "keyEnumerator"), "allObjects") : 0;
}
static inline int
mkd_visible(id w)
{
	return w && MB(w, "isVisible");
}
static inline long
mkd_winnum(id w)
{
	return w ? ML(w, "windowNumber") : 0;
}
#define mkd_nc() MC("NSNotificationCenter", "defaultCenter")
#define mkd_dnc() MC("NSDistributedNotificationCenter", "defaultCenter")
#define mkd_ws() MC("NSWorkspace", "sharedWorkspace")
#define mkd_ws_nc() MID(mkd_ws(), "notificationCenter")
#define mkd_screens() MC("NSScreen", "screens")
#define mkd_weakmap() MC("NSMapTable", "weakToStrongObjectsMapTable")
#define mkd_weakset() MC("NSHashTable", "weakObjectsHashTable")
#define mkd_assoc(o, k) objc_getAssociatedObject((o), (k))
#define mkd_setassoc(o, k, v)                  \
        objc_setAssociatedObject((o), (k), (v), \
                                 OBJC_ASSOCIATION_RETAIN_NONATOMIC)
static inline void *
mkd_assoc_pod(id o, const void *k, size_t sz, int create)
{
	id d = o ? mkd_assoc(o, k) : 0;
	CFMutableDataRef m;
	unsigned char *p;

	if (d)
		return CFDataGetMutableBytePtr((CFMutableDataRef)d);
	if (!create || !o || !(m = CFDataCreateMutable(NULL, (CFIndex)sz)))
		return NULL;
	CFDataSetLength(m, (CFIndex)sz);
	p = CFDataGetMutableBytePtr(m);
	memset(p, 0, sz);
	mkd_setassoc(o, k, (id)m);
	CFRelease(m);
	return p;
}
#define mkd_dnc_post(n, o, info)                                            \
        MSG4(void, mkd_dnc(),                                               \
             "postNotificationName:object:userInfo:deliverImmediately:", id, \
             (n), id, (o), id, (info), BOOL, YES)
static inline void
mkd_tx_begin(void)
{
	id tx = CLS("CATransaction");
	MV(tx, "begin");
	MV1(tx, "setDisableActions:", BOOL, YES);
}
#define mkd_tx_commit() MV(CLS("CATransaction"), "commit")

static inline id
mkd_ivar_obj(id o, const char *name)
{
	Ivar iv =
		o ? class_getInstanceVariable(object_getClass(o), name) : NULL;

	return iv ? object_getIvar(o, iv) : 0;
}

static inline id
mkd_no_layer_actions(void)
{
	static const char *const keys[] = {
		"contents",       "contentsScale", "contentsRect",
		"contentsCenter", "frame",         "bounds",
		"position",       "hidden",        "backgroundColor",
		"opacity",        "sublayers",     "mask",
		"masksToBounds",  "instanceCount", "instanceTransform"
	};
	static uintptr_t actions;
	uintptr_t cur, next;
	id null_act, dict, copy;
	size_t i;

	if ((cur = __atomic_load_n(&actions, __ATOMIC_ACQUIRE)))
		return (id)cur;
	null_act = MC("NSNull", "null");
	dict = MC("NSMutableDictionary", "new");
	for (i = 0; i < sizeof(keys) / sizeof(*keys); i++)
		mkd_put(dict, keys[i], null_act);
	copy = MID(dict, "copy");
	CFRelease(dict);
	next = (uintptr_t)copy;
	cur = 0;
	if (!__atomic_compare_exchange_n(&actions, &cur, next, 0,
	                                 __ATOMIC_RELEASE, __ATOMIC_ACQUIRE)) {
		CFRelease(copy);
		return (id)cur;
	}
	return copy;
}

static inline double
mkd_backing_scale(id view, double override)
{
	id win, scr;
	double scale;

	if (override > 0)
		return override;
	win = view ? MID(view, "window") : 0;
	scale = win ? MD(win, "backingScaleFactor") : 0;
	if (scale <= 0) {
		scr = MC("NSScreen", "mainScreen");
		scale = scr ? MD(scr, "backingScaleFactor") : 0;
	}
	return scale > 0 ? scale : 2.0;
}

struct mkd_weak {
	id target;
	unsigned refs;
};

static inline struct mkd_weak *
mkd_weak_new(id obj)
{
	struct mkd_weak *w =
		(struct mkd_weak *)CFAllocatorAllocate(NULL, sizeof(*w), 0);

	if (!w)
		return NULL;
	w->target = 0;
	w->refs = 1;
	objc_initWeak(&w->target, obj);
	return w;
}

static inline struct mkd_weak *
mkd_weak_retain(struct mkd_weak *w)
{
	if (w)
		__atomic_add_fetch(&w->refs, 1, __ATOMIC_RELAXED);
	return w;
}

static inline void
mkd_weak_release(struct mkd_weak *w)
{
	if (w && __atomic_sub_fetch(&w->refs, 1, __ATOMIC_ACQ_REL) == 0) {
		objc_destroyWeak(&w->target);
		CFAllocatorDeallocate(NULL, w);
	}
}

static inline id
mkd_weak_load(struct mkd_weak *w)
{
	return w ? objc_loadWeakRetained(&w->target) : 0;
}

typedef struct objc_object *__attribute__((NSObject)) mkd_wbox;

static inline ptrdiff_t
mkd_wbox_off_(id b)
{
	static ptrdiff_t off;
	ptrdiff_t v = __atomic_load_n(&off, __ATOMIC_ACQUIRE);
	Ivar iv;

	if (!v && b &&
	    (iv = class_getInstanceVariable(object_getClass(b), "data"))) {
		v = ivar_getOffset(iv);
		__atomic_store_n(&off, v, __ATOMIC_RELEASE);
	}
	return v;
}

static inline void
mkd_wbox_dealloc_(id self, SEL cmd)
{
	ptrdiff_t off = mkd_wbox_off_(self);
	struct mkd_weak **sl;

	if (off) {
		sl = (struct mkd_weak **)((char *)self + off);
		if (*sl) {
			mkd_weak_release(*sl);
			*sl = NULL;
		}
	}
	MSUPER(void, self, CLS("NSObject"), cmd);
}

static inline mkd_wbox
mkd_wbox_new(id target)
{
	static const char hex[] = "0123456789abcdef";
	static uintptr_t cls;
	static ptrdiff_t off;
	Class c = (Class)__atomic_load_n(&cls, __ATOMIC_ACQUIRE);
	ptrdiff_t o = __atomic_load_n(&off, __ATOMIC_ACQUIRE);
	struct mkd_weak *w;
	Class sup, nc;
	Ivar iv;
	id b;

	if (!c || !o) {
		char nm[40];
		uintptr_t idv = (uintptr_t)&cls;
		size_t i, p = 0;

		memcpy(nm, "MKDWeakBox_", 11);
		p = 11;
		for (i = sizeof(idv) * 2; i > 0; i--)
			nm[p++] = hex[(idv >> ((i - 1) * 4)) & 0xf];
		nm[p] = '\0';
		c = objc_lookUpClass(nm);
		if (!c && (sup = objc_getClass("NSObject"))) {
			if ((nc = objc_allocateClassPair(sup, nm, 0))) {
				if (!class_addIvar(nc, "data", sizeof(w),
				                   sizeof(void *) == 8 ? 3 : 2,
				                   "?") ||
				    !class_addMethod(nc, MKD_SEL("dealloc"),
				                     (IMP)mkd_wbox_dealloc_,
				                     "v16@0:8")) {
					objc_disposeClassPair(nc);
				} else {
					objc_registerClassPair(nc);
					c = nc;
				}
			} else {
				c = objc_lookUpClass(nm);
			}
		}
		if (c && (iv = class_getInstanceVariable(c, "data"))) {
			o = ivar_getOffset(iv);
			__atomic_store_n(&off, o, __ATOMIC_RELEASE);
			__atomic_store_n(&cls, (uintptr_t)c, __ATOMIC_RELEASE);
		}
	}
	if (!c || !o || !(w = mkd_weak_new(target)))
		return NULL;
	if (!(b = MID((id)c, "new"))) {
		mkd_weak_release(w);
		return NULL;
	}
	*(struct mkd_weak **)((char *)b + o) = w;
	return (mkd_wbox)b;
}

static inline id
mkd_wbox_load(mkd_wbox b)
{
	ptrdiff_t off = mkd_wbox_off_((id)b);

	return off ? mkd_weak_load(*(struct mkd_weak **)((char *)b + off)) :
	             0;
}

static inline id
mkd_wassoc_get(id o, const void *k)
{
	id b = o ? mkd_assoc(o, k) : 0;

	return b ? mkd_ar(mkd_wbox_load((mkd_wbox)b)) : 0;
}

static inline void
mkd_wassoc_set(id o, const void *k, id v)
{
	mkd_wbox b;

	if (!o)
		return;
	if (!v) {
		mkd_setassoc(o, k, 0);
		return;
	}
	if ((b = mkd_wbox_new(v))) {
		mkd_setassoc(o, k, (id)b);
		CFRelease(b);
	}
}

static inline id
mkd_json_decode(id data, unsigned long opts)
{
	return data ? MSG3(id, CLS("NSJSONSerialization"),
	                   "JSONObjectWithData:options:error:", id, data,
	                   unsigned long, opts, id *, NULL) :
	              0;
}

static inline id
mkd_json_encode(id obj, unsigned long opts)
{
	return obj ? MSG3(id, CLS("NSJSONSerialization"),
	                  "dataWithJSONObject:options:error:", id, obj,
	                  unsigned long, opts, id *, NULL) :
	             0;
}

#ifdef EOF
static inline void
mkd_try_log_catch_(id exc, void *ctx)
{
	const char *where = (const char *)ctx;
	id reason = exc ? MID(exc, "reason") : 0;
	const char *rs = reason ? mkd_cstr(reason) : NULL;

	fprintf(stderr, "Panel exception (%s): %s\n", where,
	        rs ? rs : "unknown");
}
#endif

#if defined(CGGEOMETRY_H_) || defined(CF_DEFINES_CG_TYPES)
static inline id
mkd_rectval(CGRect r)
{
	return MSG1(id, CLS("NSValue"), "valueWithRect:", CGRect, r);
}
#define mkd_frame(v) MRECT((v), "frame")
#define mkd_bounds(v) MRECT((v), "bounds")
static inline void
mkd_setframe(id v, CGRect r)
{
	MV1(v, "setFrame:", CGRect, r);
}
static inline void
mkd_set_frame_if(id o, CGRect r)
{
	CGRect f = mkd_frame(o);

	if (f.origin.x != r.origin.x || f.origin.y != r.origin.y ||
	    f.size.width != r.size.width || f.size.height != r.size.height)
		mkd_setframe(o, r);
}
static inline int
mkd_empty_rect(CGRect r)
{
	return !(r.size.width > 0 && r.size.height > 0);
}

static inline id
mkd_screen_for_rect(CGRect r)
{
	id screens = mkd_screens(), scr, best = 0;
	unsigned long i, n = mkd_count(screens);
	double area, largest = 0, x0, y0, x1, y1;
	CGRect f;

	for (i = 0; i < n; i++) {
		scr = mkd_at(screens, i);
		f = mkd_frame(scr);
		x0 = r.origin.x > f.origin.x ? r.origin.x : f.origin.x;
		y0 = r.origin.y > f.origin.y ? r.origin.y : f.origin.y;
		x1 = r.origin.x + r.size.width < f.origin.x + f.size.width ?
		             r.origin.x + r.size.width :
		             f.origin.x + f.size.width;
		y1 = r.origin.y + r.size.height < f.origin.y + f.size.height ?
		             r.origin.y + r.size.height :
		             f.origin.y + f.size.height;
		if (x1 > x0 && y1 > y0 &&
		    (area = (x1 - x0) * (y1 - y0)) > largest) {
			largest = area;
			best = scr;
		}
	}
	return best;
}
#endif

#ifdef __BLOCKS__
static inline id
mkd_addobs(id c, id n, id o, id q, void (^b)(id))
{
	return MSG4(id, c, "addObserverForName:object:queue:usingBlock:", id,
	            n, id, o, id, q, void (^)(id), b);
}

struct mkd_try_blk {
	void (^fn)(void);
	id caught;
};

static inline void
mkd_try_blk_run_(void *ctx)
{
	((struct mkd_try_blk *)ctx)->fn();
}

static inline void
mkd_try_blk_save_(id exc, void *ctx)
{
	struct mkd_try_blk *c = (struct mkd_try_blk *)ctx;

	c->caught = exc ? (id)CFRetain(exc) : 0;
}

static inline int
mkd_try_block(void (^fn)(void), void (^on_catch)(id))
{
	struct mkd_try_blk c = { fn, 0 };
	int threw = mkd_try_catch(mkd_try_blk_run_, &c,
	                           on_catch ? mkd_try_blk_save_ : NULL);

	if (threw && on_catch)
		on_catch(c.caught);
	mkd_rel(c.caught);
	return threw;
}

static inline void
mkd_try_rethrow(void (^fn)(void), void (^cleanup)(void))
{
	struct mkd_try_blk c = { fn, 0 };
	int threw = mkd_try_catch(mkd_try_blk_run_, &c, mkd_try_blk_save_);

	if (cleanup)
		cleanup();
	if (threw && c.caught)
		MV(mkd_ar(c.caught), "raise");
}

#ifdef EOF
static inline int
mkd_try_log(const char *where, void (^fn)(void))
{
	return mkd_try_block(fn, ^(id exc) {
	  mkd_try_log_catch_(exc, (void *)where);
	});
}
#endif
#endif
#endif
