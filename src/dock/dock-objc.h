#define EV "v16@0:8"
#define EO "@16@0:8"
#define EVO "v24@0:8@16"
#define EVB "v20@0:8B16"
#define ERECT "{CGRect={CGPoint=dd}{CGSize=dd}}"
#define EPSN "{CPSProcessSerNum=II}"
#define ENT dispatch_group_enter(mkd_calls())
#define LV dispatch_group_leave(mkd_calls())
#define LK(l) pthread_mutex_lock(&(l))
#define UL(l) pthread_mutex_unlock(&(l))
#define LOAD(x) __atomic_load_n(&(x), __ATOMIC_ACQUIRE)
#define STORE(x, v) __atomic_store_n(&(x), (v), __ATOMIC_RELEASE)
#define F(m) return (void)(err && (*err = (m))), -1
#define Z(c, ...) ((c) ? (void)(__VA_ARGS__) : (void)0)
#define UN __attribute__((unused))
#define U8 unsigned char
#define U32 uint32_t
#define U64 uint64_t
#define GC(s) objc_getClass(s)
#define SR(s) sel_registerName(s)
#define GIV(c, n) class_getInstanceVariable(c, n)
#define MIMP(m) method_getImplementation(m)
#define MR(o) MV((o), "release")
#define MT(o) MID((o), "retain")
#define EQ(a, b) CGRectEqualToRect(a, b)
#define RESP(o, s) mkd_responds(o, s)
#define ISK(o, c) MSG1(U8, (o), "isKindOfClass:", Class, (c))
#define dock_hook_active(h) \
        ((h)->method && MIMP((h)->method) == (h)->replacement)
#define DOCK_FLOOR_HOOKS(r, l, o, v, d, b)                          \
        { "setFloorFrame:", "v48@0:8" ERECT "16", (IMP)(r) },       \
                { "setFloorOrientation:", "v24@0:8q16", (IMP)(l) }, \
                { "appearanceDidChange:", EVO, (IMP)(o) },          \
                { "materialStyleChanged", EV, (IMP)(v) },           \
                { "borderStyleChanged", EV, (IMP)(v) },             \
                { "floorScaleFactorChanged", EV, (IMP)(v) },        \
                { "floorDisplayReconfigured", EV, (IMP)(d) },       \
                { "forceFloorLayout", EV, (IMP)(v) },               \
                { "activateFloor", EV, (IMP)(v) },                  \
                { "maximumHDRHeadroomChanged", EV, (IMP)(v) },      \
        {                                                           \
                "iconAppearanceDidChange:glassOnlyNeedsToChange:",  \
                        "v28@0:8@16B24", (IMP)(b)                   \
        }
typedef struct {
	unsigned int high, low;
} Psn;
struct dock_method_hook {
	const char *sel, *enc;
	IMP rep;
};
static inline Class
dock_tx(Class tx, int fl)
{
	if (tx) {
		MV((id)tx, "commit");
		if (fl)
			MV((id)tx, "flush");
		return Nil;
	}
	if ((tx = GC("CATransaction"))) {
		MV((id)tx, "begin");
		MV1((id)tx, "setDisableActions:", U8, 1);
	}
	return tx;
}
static inline IMP
dock_hook_orig(const struct mkd_hook *h, size_t n, SEL s)
{
	size_t i;
	for (i = 0; i < n; i++)
		if (h[i].method && method_getName(h[i].method) == s)
			return h[i].original;
	return 0;
}
static inline const char *
dock_methods(Class c, const struct dock_method_hook *sp, size_t n, Method *ms)
{
	size_t i;
	for (i = 0; i < n; i++)
		if (!(ms[i] = mkd_method(c, sp[i].sel, sp[i].enc, 0)))
			return sp[i].sel;
	return 0;
}
static inline int
dock_hooks_set(struct mkd_hook *h, const Method *m,
               const struct dock_method_hook *sp, size_t n, int on)
{
	int ok = 1;
	size_t i;
	for (i = 0; i < n; i++)
		if (on)
			mkd_hook_install(&h[i], m[i], sp[i].rep);
		else if (!mkd_hook_remove(&h[i]))
			ok = 0;
	return ok;
}
static inline int
dock_hooks_state(const struct mkd_hook *h, size_t n, int all)
{
	size_t i;
	for (i = 0; i < n; i++)
		if (all ? !dock_hook_active(&h[i]) : h[i].method != 0)
			return !all;
	return all;
}
static inline int
rd_iv(id o, const char *n, void *out, size_t sz, const char *enc)
{
	Ivar iv = o ? GIV(object_getClass(o), n) : 0;
	const char *e = iv ? ivar_getTypeEncoding(iv) : 0;
	if (!e || (!enc          ? (e[0] != '@' && e[0]) :
	           enc[0] == '!' ? strcmp(e, enc + 1) != 0 :
	                           (e[0] && strcmp(e, enc))))
		return -1;
	if (!enc && e[0] == '@')
		*(id *)out = object_getIvar(o, iv);
	else
		memcpy(out, (const char *)o + ivar_getOffset(iv), sz);
	return 0;
}
static inline int
dock_chk_methods(const Class *cs, const char *p)
{
	const char *e;
	for (; *p; p = e + strlen(e) + 1)
		if (e = p + strlen(p) + 1,
		    !mkd_method(cs[(unsigned char)*p - '0'], p + 1, e, 0))
			return 0;
	return 1;
}
