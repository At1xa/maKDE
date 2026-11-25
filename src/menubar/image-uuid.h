#ifndef MAK4_IMAGE_UUID_H
#define MAK4_IMAGE_UUID_H

/* Requires stddef.h and stdint.h. */
int mak4_image_uuid(const void *image, size_t size,
    const uint8_t expected[16]);
int mak4_symbol_uuid(const void *symbol, const uint8_t expected[16]);

#endif
