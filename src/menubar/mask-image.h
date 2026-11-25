/* Requires CoreGraphics and objc/runtime.h. */
#ifndef MAK4_MASK_IMAGE_H
#define MAK4_MASK_IMAGE_H

id mak4_panel_mask_image(CGImageRef image, CGSize size, CGFloat scale);
int mak4_panel_mask_scale_matches(id window, CGFloat scale);

#endif
