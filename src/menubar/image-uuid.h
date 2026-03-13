#ifndef MAK4_IMAGE_UUID_H
#define MAK4_IMAGE_UUID_H

/* Requires stddef.h and stdint.h. */
#ifdef __cplusplus
extern "C" {
#endif
int mak4_image_uuid(const void *image, size_t size,
    const uint8_t expected[16]);
int mak4_symbol_uuid(const void *symbol, const uint8_t expected[16]);
#ifdef __cplusplus
}
#endif

#endif
