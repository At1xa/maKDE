#include <Accelerate/Accelerate.h>
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "icon-bitmap.h"
#define R0(c)  \
        if (c) \
        return 0
int
mkd_icon_bitmap_read(const void *data, size_t size,
                      struct mkd_icon_bitmap *bm)
{
	const unsigned char *b = data;
	struct mkd_icon_bitmap h = { 0 };
	uint32_t lay = 0;
	size_t px;
	R0(!b || !bm || size < 36);
	memcpy(&h.version, b, 4);
	memcpy(&h.length, b + 4, 4);
	if (h.version == 5) {
		memcpy(&h.scale, b + 8, 28);
		h.offset = 36;
	} else if (h.version == 9 && size >= 48) {
		memcpy(&lay, b + 8, 4);
		memcpy(&h.scale, b + 12, 28);
		memcpy(&h.format, b + 40, 4);
		h.offset = 48;
		R0(lay || (h.format != MKD_ICON_RGBA8 &&
		           h.format != MKD_ICON_RGBA16F));
	} else
		return 0;
	R0(!isfinite(h.width) || !isfinite(h.height) || h.width < 1 ||
	   h.width > 4096 || h.height < 1 || h.height > 4096 ||
	   h.width != floorf(h.width) || h.height != floorf(h.height) ||
	   (h.scale != 1 && h.scale != 2));
	px = (size_t)h.width * h.scale * (size_t)h.height * h.scale *
	     (h.format == MKD_ICON_RGBA16F ? 8 : 4);
	return h.length == px && size - h.offset == px ? (*bm = h, 1) : 0;
}
int
mkd_icon_bitmap_rgba8(const void *data, size_t size, unsigned char *out,
                      size_t osz)
{
	const unsigned char *src;
	struct mkd_icon_bitmap h;
	size_t w, ht, ch;
	vImage_Buffer sb, db;

	R0(!out || !mkd_icon_bitmap_read(data, size, &h));
	w = (size_t)h.width * h.scale;
	ht = (size_t)h.height * h.scale;
	ch = w * ht * 4;
	R0(osz < ch);
	src = (const unsigned char *)data + h.offset;
	if (h.format != MKD_ICON_RGBA16F) {
		memcpy(out, src, ch);
		return 1;
	}
	sb = (vImage_Buffer){ (void *)src, ht, w * 4, w * 8 };
	db = (vImage_Buffer){ out, ht, w * 4, w * 4 };
	return vImageConvert_Planar16FtoPlanar8(&sb, &db, kvImageNoFlags) ==
	       kvImageNoError;
}
