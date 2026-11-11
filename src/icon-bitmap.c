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
	uint32_t layers, format;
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
		memcpy(&format, bytes + 40, 4);
		/* Layer archives and other pixel encodings cannot be
		 * repainted. */
		if (layers || format != 0x00200000)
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
	pixels = (size_t)h.width * h.scale * (size_t)h.height * h.scale * 4;
	if (h.length != pixels || size - h.offset != pixels)
		return 0;
	*bitmap = h;
	return 1;
}
