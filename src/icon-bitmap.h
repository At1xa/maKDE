#ifndef MAK4_ICON_BITMAP_H
#define MAK4_ICON_BITMAP_H

/* Requires stddef.h and stdint.h. */
struct mak4_icon_bitmap {
	uint32_t version, length, scale;
	float width, height, minWidth, minHeight, iconWidth, iconHeight;
	size_t offset;
};

#ifdef __cplusplus
extern "C" {
#endif
int mak4_icon_bitmap_read(const void *data, size_t size,
			  struct mak4_icon_bitmap *bitmap);
#ifdef __cplusplus
}
#endif
#endif
