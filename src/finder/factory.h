#ifndef MAK4_FINDER_FACTORY_H
#define MAK4_FINDER_FACTORY_H

/* Requires objc/runtime.h and dispatch/dispatch.h. Callback consumes +1 icon.
 */
#ifdef __cplusplus
extern "C" {
#endif
int mak4_folder_factory_install(id (*replace)(id icon, id url),
				dispatch_group_t group);
int mak4_folder_factory_active(void);
int mak4_folder_factory_generic(id icon);

int mak4_folder_factory_attached(void);
void mak4_folder_factory_restore(void);
#ifdef __cplusplus
}
#endif
#endif
