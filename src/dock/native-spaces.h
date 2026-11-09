#ifndef MAK4_DOCK_NATIVE_SPACES_H
#define MAK4_DOCK_NATIVE_SPACES_H

/* Requires CoreFoundation and stdint.h. Output is zero on failure. */
#ifdef __cplusplus
extern "C" {
#endif
int mak4_dock_workspace_count(CFArrayRef displays, int32_t *count);
/* Client processes only; requires the admitted SkyLight build. */
int mak4_dock_workspace_read(int32_t *count);
#ifdef __cplusplus
}
#endif
#endif
