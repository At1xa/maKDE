#ifndef MAK4_OBJC_H
#define MAK4_OBJC_H

/*
 * Requires CoreFoundation, objc/message.h and objc/runtime.h.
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
#define MSG(R, o, s) \
    ((R (*)(id, SEL))objc_msgSend)((id)(o), sel_registerName(s))
#define MSG1(R, o, s, T1, a1) \
    ((R (*)(id, SEL, T1))objc_msgSend)((id)(o), sel_registerName(s), (a1))
#define MSG2(R, o, s, T1, a1, T2, a2) \
    ((R (*)(id, SEL, T1, T2))objc_msgSend)((id)(o), sel_registerName(s), \
        (a1), (a2))
#define MSG3(R, o, s, T1, a1, T2, a2, T3, a3) \
    ((R (*)(id, SEL, T1, T2, T3))objc_msgSend)((id)(o), \
        sel_registerName(s), (a1), (a2), (a3))
#define MSG4(R, o, s, T1, a1, T2, a2, T3, a3, T4, a4) \
    ((R (*)(id, SEL, T1, T2, T3, T4))objc_msgSend)((id)(o), \
        sel_registerName(s), (a1), (a2), (a3), (a4))
#define CLS(name) ((id)objc_getClass(name))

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
#if !__has_feature(objc_arc)
/*
 * A string Cocoa may keep: constant CFSTR literals live in this image and
 * would dangle in caches once it unloads. Autoreleased.
 */
static inline id
mak4_string(const char *s)
{
	return ((id (*)(id, SEL))objc_msgSend)((id)CFStringCreateWithCString(
	    NULL, s, kCFStringEncodingUTF8), sel_registerName("autorelease"));
}
#define STR(s) mak4_string(s)

static inline void
mak4_raise(id name, const char *reason)
{
	MSG(void, MSG3(id, CLS("NSException"),
	    "exceptionWithName:reason:userInfo:", id, name, id,
	    STR(reason), id, 0), "raise");
}

static inline void
mak4_assign(void *field, id value)
{
	id *slot = (id *)field;

	if (value)
		CFRetain(value);
	if (*slot)
		CFRelease(*slot);
	*slot = value;
}

static inline id
mak4_get_key(id dictionary, CFStringRef key)
{
	return dictionary ? MSG1(id, dictionary, "objectForKey:", id,
	    (id)key) : 0;
}

/* A lookup does not keep its key beyond the call. */
#define mak4_get(dictionary, key) mak4_get_key((dictionary), CFSTR(key))

static inline id
mak4_get_string(id dictionary, const char *key)
{
	return dictionary ?
	    mak4_get_key(dictionary, (CFStringRef)STR(key)) : 0;
}

static inline void
mak4_put(id dictionary, const char *key, id value)
{
	MSG2(void, dictionary, "setObject:forKey:", id, value, id, STR(key));
}

static inline unsigned long
mak4_count(id collection)
{
	return collection ? MSG(unsigned long, collection, "count") : 0;
}

static inline id
mak4_at(id array, unsigned long i)
{
	return MSG1(id, array, "objectAtIndex:", unsigned long, i);
}

static inline int
mak4_kind(id object, const char *name)
{
	return object && MSG1(BOOL, object, "isKindOfClass:", id, CLS(name));
}

static inline id
mak4_number(double value)
{
	return MSG1(id, CLS("NSNumber"), "numberWithDouble:", double, value);
}

static inline id
mak4_integer(long value)
{
	return MSG1(id, CLS("NSNumber"), "numberWithLong:", long, value);
}

static inline id
mak4_boolean(int value)
{
	return MSG1(id, CLS("NSNumber"), "numberWithBool:", BOOL, value != 0);
}

static inline unsigned long
mak4_length(id string)
{
	return string ? MSG(unsigned long, string, "length") : 0;
}

static inline double
mak4_uptime(void)
{
	return MSG(double, MSG(id, CLS("NSProcessInfo"), "processInfo"),
	    "systemUptime");
}

static inline int
mak4_mainthread(void)
{
	return MSG(BOOL, CLS("NSThread"), "isMainThread");
}

static inline int
mak4_flag(id value)
{
	return value && MSG(BOOL, value, "boolValue");
}

static inline double
mak4_double(id value)
{
	return value ? MSG(double, value, "doubleValue") : 0;
}

static inline void
mak4_releasing(id *object)
{
	if (*object)
		CFRelease(*object);
}
#endif

/* Exported by libobjc; unlike objc_loadWeak it leaves no autoreleased
 * reference behind, as an ARC __weak read does not. */
id objc_loadWeakRetained(id *location);
void *objc_autoreleasePoolPush(void);
void objc_autoreleasePoolPop(void *pool);

/* A parameter type, where function pointer types must match. */
#ifdef __OBJC__
#define ARG(T) T *
#else
#define ARG(T) id
#endif
#if defined(__OBJC__) && __has_feature(objc_arc)
#define PTR(o) ((__bridge void *)(o))
#else
#define PTR(o) ((void *)(o))
#endif

/* Runs work(context); nonzero when it threw (objc-try.S, linked into
 * each module that calls it). */
__attribute__((visibility("hidden"))) int mak4_try(void (*work)(void *),
    void *context);
__attribute__((visibility("hidden"))) int mak4_try_catch(void (*fn)(void *),
    void *ctx, void (*on_catch)(id exc, void *ctx));

#endif
