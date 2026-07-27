/* Requires AppKit and CoreGraphics. */
#ifndef MAK4_MASK_IMAGE_H
#define MAK4_MASK_IMAGE_H

#ifdef __cplusplus
extern "C" {
#endif

NSImage *mak4_panel_mask_image(CGImageRef image, CGSize size, CGFloat scale);
int mak4_panel_mask_scale_matches(NSWindow *window, CGFloat scale);

#ifdef __cplusplus
}
#endif
#endif
