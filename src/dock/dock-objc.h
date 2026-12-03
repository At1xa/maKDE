/*
 * Shared internal Objective-C / C99 runtime helpers for src/dock/.
 * Requires <objc/message.h>, <objc/runtime.h>, <stddef.h>, <string.h>,
 * "../inject/calls.h", "../objc-hook.h" and "../objc.h"; callers using
 * LK/UL also require <pthread.h>.
 */

#define EV "v16@0:8"
#define EO "@16@0:8"
#define EVO "v24@0:8@16"
#define EVB "v20@0:8B16"
#define ERECT "{CGRect={CGPoint=dd}{CGSize=dd}}"
#define EPSN "{CPSProcessSerNum=II}"

#define MID(o, s) MSG(id, (o), (s))
#define MV(o, s) MSG(void, (o), (s))
#define MV1(o, s, T, a) MSG1(void, (o), (s), T, (a))
#define MV2(o, s, T1, a, T2, b) MSG2(void, (o), (s), T1, (a), T2, (b))

#define ENT dispatch_group_enter(mak4_calls())
#define LV dispatch_group_leave(mak4_calls())
#define LK(l) pthread_mutex_lock(&(l))
#define UL(l) pthread_mutex_unlock(&(l))
#define LOAD(x) __atomic_load_n(&(x), __ATOMIC_ACQUIRE)
#define STORE(x, v) __atomic_store_n(&(x), (v), __ATOMIC_RELEASE)
#define F(m) return dock_fail(err, (m))
#define UN __attribute__((unused))

typedef struct {
	unsigned int high, low;
} Psn;

struct dock_method_hook {
	const char *sel, *enc;
	IMP rep;
};

static inline int
dock_fail(const char **err, const char *msg)
{
	if (err)
		*err = msg;
	return -1;
}

static inline int
dock_responds(id o, const char *sel)
{
	return o && class_respondsToSelector(object_getClass(o),
	                                     sel_registerName(sel));
}

static inline Class
dock_tx(Class tx, int flush)
{
	if (tx) {
		MV((id)tx, "commit");
		if (flush)
			MV((id)tx, "flush");
		return Nil;
	}
	if ((tx = objc_getClass("CATransaction"))) {
		MV((id)tx, "begin");
		MV1((id)tx, "setDisableActions:", unsigned char, 1);
	}
	return tx;
}

static inline int
dock_hook_active(const struct mak4_hook *h)
{
	return h->method &&
	       method_getImplementation(h->method) == h->replacement;
}

static inline IMP
dock_hook_orig(const struct mak4_hook *hs, size_t n, SEL sel)
{
	size_t i;

	for (i = 0; i < n; i++)
		if (hs[i].method && method_getName(hs[i].method) == sel)
			return hs[i].original;
	return NULL;
}

static inline const char *
dock_methods(Class cls, const struct dock_method_hook *sp, size_t n,
             Method *ms)
{
	size_t i;

	for (i = 0; i < n; i++)
		if (!(ms[i] = mak4_method(cls, sp[i].sel, sp[i].enc, 0)))
			return sp[i].sel;
	return NULL;
}

static inline int
dock_hooks_set(struct mak4_hook *hs, const Method *ms,
               const struct dock_method_hook *sp, size_t n, int on)
{
	int ok = 1;
	size_t i;

	for (i = 0; i < n; i++)
		if (on)
			mak4_hook_install(&hs[i], ms[i], sp[i].rep);
		else if (!mak4_hook_remove(&hs[i]))
			ok = 0;
	return ok;
}
