/* Shim for untouched menu-model.c; use mak4_weak_ivar_get/set in objc-hook.h.
 */
#define mak4_weak_ivar_load(o, off) ((void *)mak4_weak_ivar_get((o), (off)))
#define mak4_weak_ivar_store(o, off, v) mak4_weak_ivar_set((o), (off), (v))
