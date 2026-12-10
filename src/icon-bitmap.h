/* Requires stddef.h and stdint.h. */
struct mak4_icon_bitmap {
	uint32_t version, length, scale;
	float width, height, minWidth, minHeight, iconWidth, iconHeight;
	uint32_t format; /* version 9 only */
	size_t offset;
};

/* Version 9 pixel formats: premultiplied sRGB RGBA8 and extended RGBA16F. */
enum {
	MAK4_ICON_RGBA8 = 0x00200000,
	MAK4_ICON_RGBA16F = 0x00400201
};

int mak4_icon_bitmap_read(const void *data, size_t size,
                          struct mak4_icon_bitmap *bitmap);
int mak4_icon_bitmap_rgba8(const void *data, size_t size, unsigned char *out,
                           size_t out_size);
