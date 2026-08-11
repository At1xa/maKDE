#ifndef MAK4_TRAY_PLACEMENT_H
#define MAK4_TRAY_PLACEMENT_H

/* Requires CoreGraphics/CoreGraphics.h and math.h. */
static inline CGRect
tray_content_rect(CGSize cell, CGSize content, double scale)
{
	return CGRectMake(round((cell.width - content.width) * scale / 2) /
	    scale, round((cell.height - content.height) * scale / 2) / scale,
	    content.width, content.height);
}

#endif
