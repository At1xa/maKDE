#ifndef MAK4_FOLDER_ARTWORK_H
#define MAK4_FOLDER_ARTWORK_H

/* Requires CoreGraphics/CoreGraphics.h and objc/objc.h. */
#ifdef __cplusplus
extern "C" {
#endif
CGImageRef mak4_folder_artwork_image(unsigned size);
id mak4_folder_artwork_images(void);
int mak4_folder_artwork_configure(const char *root);
#ifdef __cplusplus
}
#endif
#endif
