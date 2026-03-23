// Disposable SwiftUI status owner. Tests real popover anchoring after native view rehosting.
import AppKit
import SwiftUI

final class ProbeState: ObservableObject {
    @Published var open = false
    @Published var value = 0
}

struct ProbeContent: View {
    @ObservedObject var state: ProbeState
    var body: some View {
        Button("M4 \(state.value)") { state.open.toggle() }
            .buttonStyle(.plain)
            .popover(isPresented: $state.open, arrowEdge: .bottom) {
                Text("Custom status probe").padding(20)
            }
    }
}

func pump(until condition: () -> Bool, timeout: TimeInterval = 3) -> Bool {
    let deadline = Date().addingTimeInterval(timeout)
    while !condition() && Date() < deadline {
        if let event = NSApp.nextEvent(matching: .any, until: Date().addingTimeInterval(0.02),
                                      inMode: .default, dequeue: true) { NSApp.sendEvent(event) }
    }
    return condition()
}

func rect(_ value: NSRect) -> [Double] {
    [value.origin.x, value.origin.y, value.width, value.height]
}

func popover() -> NSWindow? {
    NSApp.windows.first { $0.isVisible && String(describing: type(of: $0)).contains("Popover") }
}

@main struct CustomStatusProbe {
    static func main() throws {
        guard CommandLine.arguments.count == 2 else {
            fatalError("usage: custom-status-probe OUTPUT.json")
        }
        let app = NSApplication.shared
        let previous = NSWorkspace.shared.frontmostApplication
        app.setActivationPolicy(.accessory)
        app.finishLaunching()
        app.activate(ignoringOtherApps: true)
        let state = ProbeState()
        let view = NSHostingView(rootView: ProbeContent(state: state))
        view.frame = NSRect(x: 0, y: 0, width: 80, height: 22)
        let item = NSStatusBar.system.statusItem(withLength: 80)
        item.view = view
        guard pump(until: { view.window != nil }), let native = view.window,
              let root = native.contentView else { fatalError("No native status window") }
        // WindowServer positions a newly created native status window asynchronously.
        let settled = Date().addingTimeInterval(0.3)
        _ = pump(until: { Date() >= settled })
        let savedFrame = root.frame
        let savedMask = root.autoresizingMask
        let host = NSPanel(contentRect: NSRect(x: 200, y: 200, width: savedFrame.width, height: 40),
                           styleMask: [.borderless, .nonactivatingPanel], backing: .buffered, defer: false)
        host.isReleasedWhenClosed = false
        host.level = .statusBar
        host.hidesOnDeactivate = false
        var report: [String: Any] = ["nativeRootClass": String(describing: type(of: root)),
                                     "customViewClass": String(describing: type(of: view))]
        func closePopover() {
            state.open = false
            _ = pump(until: { popover() == nil })
        }
        func sample(_ phase: String) {
            state.open = true
            let appeared = pump(until: { popover() != nil })
            let frame = popover()?.frame ?? .zero
            let source = view.window?.convertToScreen(view.convert(view.bounds, to: nil)) ?? .zero
            let gap = min(abs(frame.minY - source.maxY), abs(frame.maxY - source.minY))
            let anchored = appeared && frame.maxX >= source.minX && frame.minX <= source.maxX && gap < 40
            let entry: [String: Any] = ["appeared": appeared, "anchored": anchored,
                                        "popover": rect(frame), "source": rect(source), "edgeGap": gap]
            report[phase] = entry
            closePopover()
        }
        sample("native")
        native.contentView = NSView(frame: savedFrame)
        let container = NSView(frame: NSRect(x: 0, y: 0, width: savedFrame.width, height: 40))
        host.contentView = container
        container.addSubview(root)
        root.autoresizingMask = [.width, .minYMargin, .maxYMargin]
        root.frame = NSRect(x: 0, y: (40 - savedFrame.height) / 2,
                            width: savedFrame.width, height: savedFrame.height)
        host.orderFrontRegardless()
        let initialWidth = view.fittingSize.width
        state.value = 12345
        let modelUpdated = pump(until: { view.fittingSize.width > initialWidth + 10 })
        sample("rehosted")
        host.setFrameOrigin(NSPoint(x: 450, y: 300))
        sample("moved")
        closePopover()
        root.removeFromSuperview()
        native.contentView = root
        root.autoresizingMask = savedMask
        root.frame = savedFrame
        host.orderOut(nil)
        host.close()
        report["restored"] = view.window === native && native.contentView === root
        report["modelUpdated"] = modelUpdated
        sample("afterRestore")
        NSStatusBar.system.removeStatusItem(item)
        previous?.activate(options: [])
        let data = try JSONSerialization.data(withJSONObject: report, options: [.prettyPrinted, .sortedKeys])
        try data.write(to: URL(fileURLWithPath: CommandLine.arguments[1]), options: .atomic)
        let anchored = ["native", "rehosted", "moved", "afterRestore"].allSatisfy { phase -> Bool in
            guard let entry = report[phase] as? [String: Any] else { return false }
            return entry["anchored"] as? Bool ?? false
        }
        let restored = report["restored"] as? Bool ?? false
        let passed = anchored && restored && modelUpdated
        print("\(passed ? "PASS" : "FAIL"): SwiftUI popover rehosting, movement and native restoration")
        if !passed { exit(1) }
    }
}
