#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "icon-bitmap.h"

int
mak4_icon_bitmap_read(const void *data, size_t size,
		      struct mak4_icon_bitmap *bitmap)
{
	const unsigned char *bytes = data;
	struct mak4_icon_bitmap h = {0};
	uint32_t layers;
	size_t pixels;

	if (!bytes || !bitmap || size < 36)
		return 0;
	memcpy(&h.version, bytes, 4);
	memcpy(&h.length, bytes + 4, 4);
	if (h.version == 5) {
		memcpy(&h.scale, bytes + 8, 28);
		h.offset = 36;
	} else if (h.version == 9 && size >= 48) {
		memcpy(&layers, bytes + 8, 4);
		memcpy(&h.scale, bytes + 12, 28);
		memcpy(&h.format, bytes + 40, 4);
		/* Layer archives and other pixel encodings cannot be
		 * repainted. */
		if (layers || (h.format != MAK4_ICON_RGBA8 &&
		               h.format != MAK4_ICON_RGBA16F))
			return 0;
		h.offset = 48;
	} else {
		return 0;
	}
	if (!isfinite(h.width) || !isfinite(h.height) || h.width < 1 ||
	    h.width > 4096 || h.height < 1 || h.height > 4096 ||
	    h.width != floorf(h.width) || h.height != floorf(h.height) ||
	    (h.scale != 1 && h.scale != 2))
		return 0;
	pixels = (size_t)h.width * h.scale * (size_t)h.height * h.scale *
	         (h.format == MAK4_ICON_RGBA16F ? 8 : 4);
	if (h.length != pixels || size - h.offset != pixels)
		return 0;
	*bitmap = h;
	return 1;
}

static float
half_to_float(uint16_t h)
{
	uint32_t sign = (uint32_t)(h & 0x8000u) << 16;
	uint32_t exp = (h >> 10) & 0x1fu;
	uint32_t mant = h & 0x3ffu;
	uint32_t bits;
	float out;
	int shift;

	if (exp == 0) {
		if (mant == 0) {
			bits = sign;
		} else {
			shift = -14;
			while ((mant & 0x400u) == 0) {
				mant <<= 1;
				shift--;
			}
			mant &= 0x3ffu;
			bits = sign | ((uint32_t)(shift + 127) << 23) |
			       (mant << 13);
		}
	} else if (exp == 31) {
		bits = sign | 0x7f800000u | (mant << 13);
	} else {
		bits = sign | ((exp + (127 - 15)) << 23) | (mant << 13);
	}
	memcpy(&out, &bits, sizeof(out));
	return out;
}

static unsigned char
half_to_u8(uint16_t h)
{
	float v = half_to_float(h);

	if (!(v > 0.0f))
		return 0;
	if (v >= 1.0f)
		return 255;
	return (unsigned char)(v * 255.0f + 0.5f);
}

int
mak4_icon_bitmap_rgba8(const void *data, size_t size,
		       unsigned char *out, size_t out_size)
{
	const unsigned char *src;
	struct mak4_icon_bitmap h;
	size_t i, channels;
	uint16_t half;

	if (!out || !mak4_icon_bitmap_read(data, size, &h))
		return 0;
	channels = (size_t)h.width * h.scale * (size_t)h.height * h.scale * 4;
	if (out_size < channels)
		return 0;
	src = (const unsigned char *)data + h.offset;
	if (h.format != MAK4_ICON_RGBA16F) {
		memcpy(out, src, channels);
		return 1;
	}
	for (i = 0; i < channels; i++) {
		memcpy(&half, src + i * 2, sizeof(half));
		out[i] = half_to_u8(half);
	}
	return 1;
}
