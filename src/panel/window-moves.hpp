// Event-driven notice of application windows moving, resizing, appearing or going away,
// for Plasma's "a window touches the panel" (Panel.qml:86-123). KWin tells Plasma about
// every window geometry change; on macOS the Accessibility API delivers the same events
// per application, so one AXObserver per running regular app reports them. No polling.
#pragma once
#import <AppKit/AppKit.h>
#import <ApplicationServices/ApplicationServices.h>
#include <map>

namespace panelWindows {

class WindowMoves {
public:
    using Changed = void (^)(void);

    // Starts watching every running regular application; `changed` runs on the main queue.
    void start(Changed changed) {
        stop();
        callback = changed;
        for (NSRunningApplication *app in NSWorkspace.sharedWorkspace.runningApplications) watch(app);
    }
    void watch(NSRunningApplication *app) {
        if (!callback || app.activationPolicy != NSApplicationActivationPolicyRegular) return;
        pid_t pid = app.processIdentifier;
        if (pid <= 0 || pid == getpid() || observers.count(pid)) return;
        AXObserverRef observer = nullptr;
        if (AXObserverCreate(pid, notify, &observer) != kAXErrorSuccess || !observer) return;
        AXUIElementRef application = AXUIElementCreateApplication(pid);
        // A busy app must not hold the panel: AX would otherwise wait up to 6 s per call.
        AXUIElementSetMessagingTimeout(application, 0.5);
        // Registered on the application element, these arrive for all of its windows.
        // Closing a window moves focus, which stands in for the closed window itself.
        for (CFStringRef name : {kAXWindowMovedNotification, kAXWindowResizedNotification, kAXWindowCreatedNotification,
                                 kAXWindowMiniaturizedNotification, kAXWindowDeminiaturizedNotification,
                                 kAXFocusedWindowChangedNotification})
            AXObserverAddNotification(observer, application, name, this);
        CFRunLoopAddSource(CFRunLoopGetMain(), AXObserverGetRunLoopSource(observer), kCFRunLoopCommonModes);
        observers[pid] = {observer, application};
    }
    void forget(pid_t pid) {
        auto found = observers.find(pid);
        if (found == observers.end()) return;
        release(found->second);
        observers.erase(found);
    }
    void stop() {
        for (auto &entry : observers) release(entry.second);
        observers.clear();
        callback = nil;
    }
    size_t watched() const { return observers.size(); }
    ~WindowMoves() { stop(); }

private:
    struct Watch {
        AXObserverRef observer;
        AXUIElementRef application;
    };
    std::map<pid_t, Watch> observers;
    Changed callback = nil;

    static void notify(AXObserverRef, AXUIElementRef, CFStringRef, void *context) {
        auto self = static_cast<WindowMoves *>(context);
        if (self->callback) self->callback();
    }
    static void release(Watch &watch) {
        CFRunLoopRemoveSource(CFRunLoopGetMain(), AXObserverGetRunLoopSource(watch.observer), kCFRunLoopCommonModes);
        CFRelease(watch.observer);
        CFRelease(watch.application);
    }
};

}
