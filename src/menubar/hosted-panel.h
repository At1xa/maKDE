#ifndef MAK4_HOSTED_PANEL_H
#define MAK4_HOSTED_PANEL_H

/* Requires AppKit. Panel creation and retirement run on the main thread. */
struct Mak4HostedPanelCalls {
	void (*pointer)(NSWindow *panel, NSEvent *event);
	void (*press)(NSPanel *panel, NSEvent *event, double lastpointer);
};

#ifdef __cplusplus
extern "C" {
#endif

NSPanel *mak4_hosted_panel_create(NSRect frame,
    const struct Mak4HostedPanelCalls *calls);
void mak4_hosted_panel_content(NSPanel *panel, NSView *content);
void mak4_hosted_panel_frame(NSWindow *panel, NSRect frame);
void mak4_hosted_panel_input(NSPanel *panel, int hosted);
void mak4_hosted_current_event(NSEvent *event);
/* Call after callbacks and autorelease pools drain.
 * Zero means panels remain. */
int mak4_hosted_panel_clear(void);

#ifdef __cplusplus
}
#endif
#endif
