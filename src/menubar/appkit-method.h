#ifndef MAK4_APPKIT_METHOD_H
#define MAK4_APPKIT_METHOD_H

/* Requires objc/runtime.h. Admits the inspected AppKit image and encoding. */
#ifdef __cplusplus
extern "C" {
#endif
Method mak4_appkit_method(Class type, const char *name,
    const char *encoding, int meta);
#ifdef __cplusplus
}
#endif
#endif
