#ifndef MAK4_FOLDER_IMAGE_H
#define MAK4_FOLDER_IMAGE_H

/* Requires objc/runtime.h and dispatch/dispatch.h. */
#ifdef __cplusplus
extern "C" {
#endif
id mak4_folder_image(id images, id descriptor);
unsigned mak4_folder_images_migrate(Class current, dispatch_group_t group);
void mak4_folder_images_restore(void);
#ifdef __cplusplus
}
#endif
#endif
