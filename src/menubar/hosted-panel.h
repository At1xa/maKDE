#ifndef MAK4_HOSTED_PANEL_H
#define MAK4_HOSTED_PANEL_H

/* Requires CoreGraphics, objc/runtime.h and objc.h. Panel creation and
 * retirement run on the main thread. */
struct Mak4HostedPanelCalls {
	void (*pointer)(ARG(NSWindow) panel, ARG(NSEvent) event);
	void (*press)(ARG(NSPanel) panel, ARG(NSEvent) event, double lastpointer);
};

#ifdef __cplusplus
extern "C" {
#endif

/* Autoreleased. */
id mak4_hosted_panel_create(CGRect frame,
    const struct Mak4HostedPanelCalls *calls);
void mak4_hosted_panel_content(id panel, id content);
void mak4_hosted_panel_frame(id panel, CGRect frame);
void mak4_hosted_panel_input(id panel, int hosted);
void mak4_hosted_current_event(id event);
/* Call after callbacks and autorelease pools drain.
 * Zero means panels remain. */
int mak4_hosted_panel_clear(void);

#ifdef __cplusplus
}
#endif
#endif
