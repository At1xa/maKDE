/* Requires stddef.h and stdint.h; objc/runtime.h for AppKit checks. */
int mkd_image_uuid(const void *image, size_t size,
                    const uint8_t expected[16]);
int mkd_symbol_uuid(const void *symbol, const uint8_t expected[16]);
#ifdef _OBJC_RUNTIME_H
int mkd_appkit_implementation(IMP implementation);
Method mkd_appkit_method(Class type, const char *name, const char *encoding,
                          int meta);
#endif
