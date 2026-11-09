#ifndef MAK4_DOCK_NATIVE_GEOMETRY_H
#define MAK4_DOCK_NATIVE_GEOMETRY_H

/* Requires CoreGraphics and stdint.h. Client processes only. */
struct mak4_dock_geometry {
	CGRect frame;
	int32_t reason, orientation;
};
#ifdef __cplusplus
extern "C" {
#endif
/* Output is unchanged on failure. Uses only the admitted SkyLight build. */
int mak4_dock_geometry_read(struct mak4_dock_geometry *geometry);
#ifdef __cplusplus
}
#endif
#endif
