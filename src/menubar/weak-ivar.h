/* Shim for untouched menu-model.c; use mkd_weak_ivar_get/set in objc-hook.h.
 */
#define mkd_weak_ivar_load(o, off) ((void *)mkd_weak_ivar_get((o), (off)))
#define mkd_weak_ivar_store(o, off, v) mkd_weak_ivar_set((o), (off), (v))
