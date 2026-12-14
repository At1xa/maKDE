#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "icon-bitmap.h"
#define R0(c)  \
        if (c) \
        return 0
int
mak4_icon_bitmap_read(const void *data, size_t size,
                      struct mak4_icon_bitmap *bm)
{
	const unsigned char *b = data;
	struct mak4_icon_bitmap h = { 0 };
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
		R0(lay || (h.format != MAK4_ICON_RGBA8 &&
		           h.format != MAK4_ICON_RGBA16F));
	} else
		return 0;
	R0(!isfinite(h.width) || !isfinite(h.height) || h.width < 1 ||
	   h.width > 4096 || h.height < 1 || h.height > 4096 ||
	   h.width != floorf(h.width) || h.height != floorf(h.height) ||
	   (h.scale != 1 && h.scale != 2));
	px = (size_t)h.width * h.scale * (size_t)h.height * h.scale *
	     (h.format == MAK4_ICON_RGBA16F ? 8 : 4);
	return h.length == px && size - h.offset == px ? (*bm = h, 1) : 0;
}
int
mak4_icon_bitmap_rgba8(const void *data, size_t size, unsigned char *out,
                       size_t osz)
{
	const unsigned char *src;
	struct mak4_icon_bitmap h;
	size_t i, ch;
	uint16_t hf;
	uint32_t s, e, m, bits;
	int sh;
	float v;
	R0(!out || !mak4_icon_bitmap_read(data, size, &h));
	ch = (size_t)h.width * h.scale * (size_t)h.height * h.scale * 4;
	R0(osz < ch);
	src = (const unsigned char *)data + h.offset;
	if (h.format != MAK4_ICON_RGBA16F) {
		memcpy(out, src, ch);
		return 1;
	}
	for (i = 0; i < ch; i++) {
		memcpy(&hf, src + i * 2, 2);
		s = (uint32_t)(hf & 0x8000u) << 16;
		e = (hf >> 10) & 31u;
		m = hf & 0x3ffu;
		if (!e && m) {
			for (sh = -14; !(m & 0x400u); m <<= 1, sh--)
				;
			bits = s | ((uint32_t)(sh + 127) << 23) |
			       ((m & 0x3ffu) << 13);
		} else
			bits = s | (m << 13) |
			       (e == 31 ? 0x7f800000u :
			        e       ? (e + 112) << 23 :
			                  0);
		memcpy(&v, &bits, 4);
		out[i] = !(v > 0.f) ? 0 :
		         v >= 1.f   ? 255 :
		                      (unsigned char)(v * 255.f + .5f);
	}
	return 1;
}
