/* Requires stddef.h and stdint.h; objc/runtime.h for mak4_appkit_method. */
int mak4_image_uuid(const void *image, size_t size,
                    const uint8_t expected[16]);
int mak4_symbol_uuid(const void *symbol, const uint8_t expected[16]);
#ifdef _OBJC_RUNTIME_H
Method mak4_appkit_method(Class type, const char *name, const char *encoding,
                          int meta);
#endif
