// Extended SwiftUI status-item probe:
// 1. Windowless creation of NSHostingView under menubar-status-test.dylib (zero native windows)
// 2. Multi-control SwiftUI HStack (2 Buttons + Toggle) AX discovery & keyboard Tab/Space navigation
// 3. Space & display/scale transitions (1x <-> 2x, moved slots, NSWorkspaceActiveSpaceDidChangeNotification)
// 4. Other event types (right-click, other-click, mouseMoved, mouseDragged, 2D scroll, keyDown/Up, modifiers)
// 5. Clean native restoration with continuous NSWindow identity.
import AppKit
import SwiftUI

final class ExtendedState: ObservableObject {
    @Published var alpha = 0
    @Published var beta = 0
    @Published var toggled = false
    @Published var open = false
}

struct ExtendedContent: View {
    @ObservedObject var state: ExtendedState
    var body: some View {
        HStack(spacing: 4) {
            Button("A\(state.alpha)") { state.alpha += 1; state.open.toggle() }
                .buttonStyle(.plain)
                .popover(isPresented: $state.open, arrowEdge: .bottom) {
                    Text("SwiftUI extended probe").padding(12)
                }
            Button("B\(state.beta)") { state.beta += 1 }
                .buttonStyle(.plain)
            Toggle("T", isOn: $state.toggled)
                .toggleStyle(.checkbox)
        }
        .padding(.horizontal, 4)
    }
}

final class TrackingHostingView<Content: View>: NSHostingView<Content> {
    var rightDown = 0
    var otherDown = 0
    var moved = 0
    var dragged = 0
    var scrollCount = 0
    var lastDeltaX: CGFloat = 0
    var lastDeltaY: CGFloat = 0
    var keyDowns = 0
    var backingChanges = 0

    override func rightMouseDown(with event: NSEvent) {
        rightDown += 1
        super.rightMouseDown(with: event)
    }
    override func otherMouseDown(with event: NSEvent) {
        otherDown += 1
        super.otherMouseDown(with: event)
    }
    override func mouseMoved(with event: NSEvent) {
        moved += 1
        super.mouseMoved(with: event)
    }
    override func mouseDragged(with event: NSEvent) {
        dragged += 1
        super.mouseDragged(with: event)
    }
    override func scrollWheel(with event: NSEvent) {
        scrollCount += 1
        lastDeltaX = event.deltaX
        lastDeltaY = event.deltaY
        super.scrollWheel(with: event)
    }
    override func keyDown(with event: NSEvent) {
        keyDowns += 1
        super.keyDown(with: event)
    }
    override func viewDidChangeBackingProperties() {
        backingChanges += 1
        super.viewDidChangeBackingProperties()
    }
}

func check(_ cond: Bool, _ msg: String) {
    if !cond {
        fputs("FAIL: \(msg)\n", stderr)
        exit(1)
    }
}

func pump(_ seconds: TimeInterval = 0.05) {
    let deadline = Date().addingTimeInterval(seconds)
    while Date() < deadline {
        if let e = NSApp.nextEvent(matching: .any, until: Date().addingTimeInterval(0.01),
                                   inMode: .default, dequeue: true) {
            NSApp.sendEvent(e)
        }
    }
}

final class FullscreenTransition: NSObject, NSWindowDelegate {
    private(set) var restored = false
    private var entered = false
    private var exited = false
    private var failed = false

    func windowDidEnterFullScreen(_ notification: Notification) { entered = true }
    func windowDidExitFullScreen(_ notification: Notification) { exited = true }
    func windowDidFailToEnterFullScreen(_ window: NSWindow) { failed = true }
    func windowDidFailToExitFullScreen(_ window: NSWindow) { failed = true }

    private func wait(_ condition: () -> Bool) -> Bool {
        let deadline = Date().addingTimeInterval(8)
        while !condition() && !failed && Date() < deadline { pump(0.01) }
        return condition() && !failed
    }

    func run(space: () -> UInt64, validate: (String) -> Bool) -> Bool {
        let previous = NSWorkspace.shared.frontmostApplication
        let initialSpace = space()
        let window = NSWindow(contentRect: NSRect(x: 200, y: 200, width: 480, height: 300),
            styleMask: [.titled, .closable, .resizable], backing: .buffered, defer: true)
        window.title = "mak4 SwiftUI retirement fixture"
        window.isReleasedWhenClosed = false
        window.collectionBehavior = [.fullScreenPrimary]
        window.delegate = self
        defer {
            if window.styleMask.contains(.fullScreen) {
                failed = false
                window.toggleFullScreen(nil)
                _ = wait { self.exited }
            }
            window.close()
            NSApp.setActivationPolicy(.prohibited)
            previous?.activate(options: [])
            restored = wait {
                space() == initialSpace && (previous == nil || previous!.isTerminated ||
                    NSWorkspace.shared.frontmostApplication?.processIdentifier == previous!.processIdentifier)
            }
        }
        guard initialSpace != 0 else { return false }
        NSApp.setActivationPolicy(.regular)
        NSApp.activate(ignoringOtherApps: true)
        window.makeKeyAndOrderFront(nil)
        guard wait({ NSApp.isActive && window.isKeyWindow && window.isOnActiveSpace }) else {
            fputs("fullscreen fixture did not become active\n", stderr)
            return false
        }
        window.toggleFullScreen(nil)
        guard wait({ self.entered && space() != initialSpace && space() != 0 }) else {
            fputs("fullscreen fixture did not enter a new Space\n", stderr)
            return false
        }
        print("live fullscreen Space=\(space()) from=\(initialSpace)")
        pump(0.1)
        guard validate("fullscreen") else { return false }
        window.toggleFullScreen(nil)
        guard wait({ self.exited && space() == initialSpace }) else {
            fputs("fullscreen fixture did not return to its original Space\n", stderr)
            return false
        }
        pump(0.1)
        return validate("desktop")
    }
}

func displayRoundTrip(probe: String, scale: Bool, validate: (String) -> Bool) -> Bool {
    guard let screen = NSScreen.screens.first else { return false }
    let original = screen.frame
    let originalScale = screen.backingScaleFactor
    let windowFrame = NSRect(x: 120, y: 120, width: 480, height: 300)
    let window = NSWindow(contentRect: windowFrame,
        styleMask: [.titled, .resizable, .closable], backing: .buffered, defer: true)
    window.title = "mak4 display restoration fixture"
    window.isReleasedWhenClosed = false
    window.orderFrontRegardless()
    let savedFrame = window.frame
    var changedMode = false
    let observer = NotificationCenter.default.addObserver(
        forName: NSApplication.didChangeScreenParametersNotification, object: nil, queue: .main) { _ in
        if NSScreen.screens.first?.frame != original ||
            NSScreen.screens.first?.backingScaleFactor != originalScale {
            changedMode = true
        } else if changedMode {
            window.setFrame(NSRect(x: 200, y: 160, width: 420, height: 280), display: true)
        }
    }
    defer {
        NotificationCenter.default.removeObserver(observer)
        window.close()
    }


    let previous = NSWorkspace.shared.frontmostApplication?.processIdentifier
    let process = Process()
    process.executableURL = URL(fileURLWithPath: probe)
    process.arguments = (scale ? ["--scale"] : []) + ["1", "/bin/sleep", "5"]
    do { try process.run() } catch {
        fputs("display probe launch failed: \(error)\n", stderr)
        return false
    }
    defer {
        if process.isRunning { process.terminate() }
        while process.isRunning { pump(0.05) }
    }
    let deadline = Date().addingTimeInterval(8)
    while process.isRunning && NSScreen.screens.first?.frame == original &&
        NSScreen.screens.first?.backingScaleFactor == originalScale && Date() < deadline {
        pump(0.05)
    }
    guard process.isRunning, let changed = NSScreen.screens.first?.frame,
        changed != original || NSScreen.screens.first?.backingScaleFactor != originalScale else { return false }
    if scale && NSScreen.screens.first?.backingScaleFactor == originalScale { return false }
    print("live display frame \(original) -> \(changed), scale \(originalScale) -> \(NSScreen.screens.first!.backingScaleFactor)")
    guard validate("display-mode") else { return false }
    window.setFrame(NSRect(x: 200, y: 160, width: 420, height: 280), display: true)
    guard window.frame != savedFrame else { return false }
    let restoredDeadline = Date().addingTimeInterval(12)
    while process.isRunning && Date() < restoredDeadline { pump(0.05) }
    guard !process.isRunning, process.terminationStatus == 0 else { return false }
    pump(0.2)
    guard window.frame == savedFrame, NSScreen.screens.first?.frame == original,
        NSScreen.screens.first?.backingScaleFactor == originalScale,
        NSWorkspace.shared.frontmostApplication?.processIdentifier == previous else { return false }
    return validate("display-restored")
}

@_silgen_name("mak4_status_pixels_listen")
func mak4_status_pixels_listen(_ service: UnsafePointer<CChar>, _ port: UnsafeMutablePointer<mach_port_t>) -> kern_return_t
@_silgen_name("mak4_status_pixels_close")
func mak4_status_pixels_close(_ port: mach_port_t)
@_silgen_name("mak4_status_transition_state")
func mak4_status_transition_state(_ fullscreen: Int32, _ space: UInt64) -> Int32

@_silgen_name("mak4_status_transition_pixels")
func mak4_status_transition_pixels(_ port: mach_port_t, _ identity: UInt64, _ scale: Int32) -> Int32

@_silgen_name("mak4_status_transition_text_pixels")
func mak4_status_transition_text_pixels() -> Int32

@_silgen_name("mak4_status_transition_pixel_hash")
func mak4_status_transition_pixel_hash() -> UInt64

@_silgen_name("mak4_status_transition_pixel_sequence")
func mak4_status_transition_pixel_sequence() -> UInt64

typealias CallFn = @convention(c) (UnsafePointer<CChar>, UnsafePointer<CChar>) -> UnsafePointer<CChar>?
typealias StateFn = @convention(c) (AnyObject) -> AnyObject?
typealias AxFn = @convention(c) (AnyObject, Int32) -> AnyObject?

@main struct SwiftUIExtendedProbe {
    static func main() throws {
        let live = CommandLine.arguments.count == 4 && CommandLine.arguments[3] == "--fullscreen"
        let appearance = CommandLine.arguments.count == 4 && CommandLine.arguments[3] == "--appearance"
        let topology = CommandLine.arguments.count == 4 && CommandLine.arguments[3] == "--topology"
        let repaint = CommandLine.arguments.count == 4 && CommandLine.arguments[3] == "--repaint"
        let scale = CommandLine.arguments.count == 4 && CommandLine.arguments[3] == "--scale"
        let display = scale || (CommandLine.arguments.count == 4 && CommandLine.arguments[3] == "--display")
        guard CommandLine.arguments.count == 3 || live || display || repaint || appearance || topology else {
            fputs("usage: status-swiftui-extended STATUS_TEST_DYLIB AX_REQUESTER [--fullscreen|--display|--scale|--repaint|--appearance|--topology]\n", stderr)
            exit(2)
        }
        let app = NSApplication.shared
        app.setActivationPolicy(.prohibited)
        app.finishLaunching()

        let ch = ProcessInfo.processInfo.environment["MAK4_PANEL_CHANNEL"] ?? "swiftui-extended"
        let service = "org.mak4.panel.status-pixels.\(ch)"
        var receiver: mach_port_t = 0
        let listened = service.withCString { mak4_status_pixels_listen($0, &receiver) }
        check(listened == KERN_SUCCESS, "pixel receiver listen")
        defer { mak4_status_pixels_close(receiver) }

        let tmp = URL(fileURLWithPath: NSTemporaryDirectory())
            .appendingPathComponent("mak4-swiftui-ext-\(getpid())")
        try FileManager.default.createDirectory(at: tmp, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: tmp) }
        try "{\"location\":\"top\",\"integrated\":true,\"thickness\":48,\"customViews\":true}"
            .write(to: tmp.appendingPathComponent("bar.json"), atomically: true, encoding: .utf8)

        guard let handle = dlopen(CommandLine.arguments[1], RTLD_NOW | RTLD_LOCAL),
              let sym = dlsym(handle, "mak4_menubar_status_call"),
              let stateSym = dlsym(handle, "mak4_status_lifecycle_state"),
              let axSym = dlsym(handle, "mak4_status_accessibility") else {
            fputs("FAIL: cannot load status test dylib\n", stderr)
            exit(1)
        }
        let call = unsafeBitCast(sym, to: CallFn.self)
        let stateFn = unsafeBitCast(stateSym, to: StateFn.self)
        let axFn = unsafeBitCast(axSym, to: AxFn.self)
        func run(_ verb: String, _ arg: String) -> String {
            let ptr = verb.withCString { v in arg.withCString { a in call(v, a) } }
            return ptr.map { String(cString: $0) } ?? ""
        }

        check(run("set", tmp.path).hasPrefix("PASS:"), "initial set")

        // 1. Windowless SwiftUI status item creation (no native status window!)
        let state = ExtendedState()
        let hosting = TrackingHostingView(rootView: ExtendedContent(state: state))
        hosting.frame = NSRect(x: 0, y: 0, width: 110, height: 22)
        let item = NSStatusBar.system.statusItem(withLength: 110)
        item.view = hosting
        pump(0.1)

        guard let modelWindow = hosting.window else {
            check(false, "SwiftUI hosting view must get paused unbacked modelWindow")
            exit(1)
        }
        check(modelWindow.windowNumber == -1, "SwiftUI modelWindow must be unbacked (windowNumber == -1)")
        let fWindowIvar = class_getInstanceVariable(NSStatusItem.self, "_fWindow")!
        let cgsIvar = class_getInstanceVariable(NSStatusItem.self, "_cgsItem")!
        check(object_getIvar(item, fWindowIvar) == nil, "_fWindow must stay nil")
        check(object_getIvar(item, cgsIvar) == nil, "_cgsItem must stay nil")

        // 2. Discover multi-control SwiftUI AX elements
        let requester = Process()
        requester.executableURL = URL(fileURLWithPath: CommandLine.arguments[2])
        requester.arguments = [String(getpid())]
        try requester.run()
        while requester.isRunning { pump(0.01) }
        check(requester.terminationStatus == 0, "external AX request")
        check(run("set", tmp.path).hasPrefix("PASS:"), "republish set")
        pump(0.1)
        guard let record = stateFn(item) as? [String: Any],
              let wid = record["identity"] as? UInt64,
              let axDesc = axFn(hosting, 0) as? [String: Any],
              let controls = axDesc["axControls"] as? [[String: Any]] else {
            check(false, "SwiftUI record and axControls published")
            exit(1)
        }
        check(controls.count >= 3, "Expected >=3 SwiftUI controls (2 buttons + toggle), got \(controls.count)")

        // Place on screen 1 at 2x scale
        check(run("remote-status-layout", "\(getpid()) 1000 800 48 1").hasPrefix("PASS:"), "panel layout")
        let layout1 = "[{\"window\":\(wid),\"frame\":\"{{300, 800}, {110, 48}}\",\"cell\":\"{110, 48}\",\"visible\":true,\"scale\":2}]"
        check(run("remote-layout", layout1).hasPrefix("PASS:"), "place slot 1")
        pump(0.05)

        // Activate every SwiftUI control independently via remote-ax
        for ctrl in controls {
            let cid = ctrl["id"] as! String
            check(run("remote-ax", "\(wid) \(cid)").hasPrefix("PASS:"), "remote-ax \(cid)")
            pump(0.05)
        }
        check(state.alpha >= 1 && state.beta >= 1 && state.toggled,
              "All 3 SwiftUI controls activated independently (a=\(state.alpha) b=\(state.beta) t=\(state.toggled))")
        state.open = false
        pump(0.05)

        func repaintBeta() -> Bool {
            _ = mak4_status_transition_pixels(receiver, wid, 0)
            let sequence = mak4_status_transition_pixel_sequence()
            let beta = controls.first { ($0["label"] as? String)?.hasPrefix("B") == true }!
            let before = state.beta
            guard run("remote-ax", "\(wid) \(beta["id"] as! String)").hasPrefix("PASS:") else { return false }
            let deadline = Date().addingTimeInterval(2)
            repeat {
                pump(0.05)
                _ = mak4_status_transition_pixels(receiver, wid, 0)
            } while mak4_status_transition_pixel_sequence() == sequence && Date() < deadline
            return state.beta == before + 1 && mak4_status_transition_pixel_sequence() > sequence
        }
        if repaint {
            check(repaintBeta(), "initial accessibility action repaints")
            check(mak4_status_transition_text_pixels() != 0,
                "SwiftUI button text appears in published pixels")
        }

        // Multi-control keyboard Tab + Space navigation
        let alphaBefore = state.alpha
        let betaBefore = state.beta
        check(run("remote-input", "\(wid) 10 10 24 1.0 0 0 1 0 0 48 09").hasPrefix("PASS:"), "Tab 1")
        check(run("remote-input", "\(wid) 11 10 24 1.0 0 0 1 0 0 48 09").hasPrefix("PASS:"), "Tab 1 release")
        check(run("remote-input", "\(wid) 10 10 24 1.1 0 0 1 0 0 49 20").hasPrefix("PASS:"), "Space 1")
        check(run("remote-input", "\(wid) 11 10 24 1.1 0 0 1 0 0 49 20").hasPrefix("PASS:"), "Space 1 release")
        check(run("remote-input", "\(wid) 10 10 24 1.2 0 0 1 0 0 48 09").hasPrefix("PASS:"), "Tab 2")
        check(run("remote-input", "\(wid) 11 10 24 1.2 0 0 1 0 0 48 09").hasPrefix("PASS:"), "Tab 2 release")
        check(run("remote-input", "\(wid) 10 10 24 1.3 0 0 1 0 0 49 20").hasPrefix("PASS:"), "Space 2")
        check(run("remote-input", "\(wid) 11 10 24 1.3 0 0 1 0 0 49 20").hasPrefix("PASS:"), "Space 2 release")
        pump(0.05)
        check(state.alpha == alphaBefore + 1 && state.beta == betaBefore + 1,
              "Tab+Space navigated across SwiftUI controls")
        state.open = false
        pump(0.05)

        if repaint {
            check(repaintBeta(), "accessibility action repaints after keyboard navigation")
        }

        // 3. Space & display/scale transition (move slot + scale 2 -> 1 -> 2 + Space change notice)
        let layout2 = "[{\"window\":\(wid),\"frame\":\"{{600, 700}, {110, 48}}\",\"cell\":\"{110, 48}\",\"visible\":true,\"scale\":1}]"
        check(run("remote-layout", layout2).hasPrefix("PASS:"), "transition slot 2 (1x)")
        NSWorkspace.shared.notificationCenter.post(
            name: NSWorkspace.activeSpaceDidChangeNotification, object: NSWorkspace.shared)
        pump(0.1)
        check(modelWindow.frame.origin.x == 600 && modelWindow.frame.origin.y == 700,
              "modelWindow followed display/Space transition")
        let layout3 = "[{\"window\":\(wid),\"frame\":\"{{400, 820}, {110, 48}}\",\"cell\":\"{110, 48}\",\"visible\":true,\"scale\":2}]"
        check(run("remote-layout", layout3).hasPrefix("PASS:"), "transition slot 3 (2x)")
        pump(0.1)
        check(modelWindow.windowNumber == -1, "still unbacked after Space/display transitions")

        if appearance {
            let savedAppearance = modelWindow.appearance
            defer { modelWindow.appearance = savedAppearance }
            for name: NSAppearance.Name in [.aqua, .darkAqua, .aqua] {
                _ = mak4_status_transition_pixels(receiver, wid, 0)
                let before = mak4_status_transition_pixel_sequence()
                let previousHash = mak4_status_transition_pixel_hash()
                modelWindow.appearance = NSAppearance(named: name)
                let deadline = Date().addingTimeInterval(2)
                repeat {
                    pump(0.05)
                    _ = mak4_status_transition_pixels(receiver, wid, 0)
                } while mak4_status_transition_pixel_sequence() == before && Date() < deadline
                check(hosting.effectiveAppearance.bestMatch(from: [.aqua, .darkAqua]) == name,
                    "retired SwiftUI inherits \(name.rawValue)")
                check(mak4_status_transition_pixel_sequence() > before,
                    "appearance change republishes SwiftUI pixels")
                check(mak4_status_transition_pixel_hash() != previousHash,
                    "appearance changes published pixel contents")
                check(mak4_status_transition_text_pixels() != 0,
                    "appearance change preserves SwiftUI text")
                check(hosting.window === modelWindow && modelWindow.windowNumber == -1 &&
                    object_getIvar(item, fWindowIvar) == nil && object_getIvar(item, cgsIvar) == nil,
                    "appearance change creates no native status resources")
                check(repaintBeta(), "control action repaints after appearance change")
                print("PASS: retired SwiftUI appearance \(name.rawValue)")
            }
            modelWindow.appearance = savedAppearance
            pump(0.1)
            check(modelWindow.appearance === savedAppearance, "original window appearance restored")
        }

        if topology {
            guard let descCls = NSClassFromString("CGVirtualDisplayDescriptor") as? NSObject.Type,
                  let dispCls = NSClassFromString("CGVirtualDisplay") as? NSObject.Type,
                  let modeCls = NSClassFromString("CGVirtualDisplayMode") as? NSObject.Type,
                  let settCls = NSClassFromString("CGVirtualDisplaySettings") as? NSObject.Type else {
                check(false, "CGVirtualDisplay classes available")
                return
            }
            let initialScreens = NSScreen.screens.count
            var screenChanges = 0
            let token = NotificationCenter.default.addObserver(
                forName: NSApplication.didChangeScreenParametersNotification,
                object: nil, queue: .main) { _ in screenChanges += 1 }
            defer { NotificationCenter.default.removeObserver(token) }

            let desc = descCls.init()
            desc.setValue("mak4-swiftui-topology", forKey: "name")
            desc.setValue(1280, forKey: "maxPixelsWide")
            desc.setValue(720, forKey: "maxPixelsHigh")
            desc.setValue(NSValue(size: NSSize(width: 300, height: 170)), forKey: "sizeInMillimeters")
            desc.setValue(0x1234, forKey: "productID")
            desc.setValue(0x5678, forKey: "vendorID")
            desc.setValue(1, forKey: "serialNum")

            typealias InitDispFn = @convention(c) (UnsafeMutableRawPointer, Selector, AnyObject) -> Unmanaged<AnyObject>?
            typealias ApplyFn = @convention(c) (AnyObject, Selector, AnyObject) -> ObjCBool
            let initSel = NSSelectorFromString("initWithDescriptor:")
            let applySel = NSSelectorFromString("applySettings:")
            let allocObj = (dispCls as AnyObject).perform(NSSelectorFromString("alloc"))!
            let initImp = class_getMethodImplementation(dispCls, initSel)!
            var virtualDisplay: AnyObject? = unsafeBitCast(initImp, to: InitDispFn.self)(allocObj.toOpaque(), initSel, desc)?.takeRetainedValue()
            defer { virtualDisplay = nil }
            check(virtualDisplay != nil, "CGVirtualDisplay created")

            let mode = modeCls.init()
            mode.setValue(1280, forKey: "width")
            mode.setValue(720, forKey: "height")
            mode.setValue(60.0, forKey: "refreshRate")
            let sett = settCls.init()
            sett.setValue([mode], forKey: "modes")
            sett.setValue(0, forKey: "hiDPI")
            let applyImp = class_getMethodImplementation(dispCls, applySel)!
            check(unsafeBitCast(applyImp, to: ApplyFn.self)(virtualDisplay!, applySel, sett).boolValue,
                  "CGVirtualDisplay settings applied")

            let connectDeadline = Date().addingTimeInterval(3)
            while (NSScreen.screens.count != initialScreens + 1 || screenChanges == 0) && Date() < connectDeadline {
                pump(0.05)
            }
            check(NSScreen.screens.count == initialScreens + 1 && screenChanges >= 1,
                  "virtual display connected and AppKit notified")
            check(hosting.window === modelWindow && modelWindow.windowNumber == -1 &&
                  object_getIvar(item, fWindowIvar) == nil && object_getIvar(item, cgsIvar) == nil,
                  "display connect creates no native status resources")

            let vScreen = NSScreen.screens.last!
            let vScale = Int32(vScreen.backingScaleFactor)
            let vFrame = NSRect(x: vScreen.frame.minX + 200, y: vScreen.frame.maxY - 80, width: 110, height: 48)
            _ = mak4_status_transition_pixels(receiver, wid, 0)
            let vLayout = "[{\"window\":\(wid),\"frame\":\"\(NSStringFromRect(vFrame))\",\"cell\":\"{110, 48}\",\"visible\":true,\"scale\":\(vScale)}]"
            check(run("remote-layout", vLayout).hasPrefix("PASS:"), "slot layout on connected display")
            pump(0.1)
            check(modelWindow.frame == vFrame, "model frame matches connected display slot")
            check(repaintBeta(), "control action repaints on connected display")
            print("PASS: retired SwiftUI display connect")

            let changesBeforeDisconnect = screenChanges
            virtualDisplay = nil
            let disconnectDeadline = Date().addingTimeInterval(3)
            while (NSScreen.screens.count != initialScreens || screenChanges == changesBeforeDisconnect) && Date() < disconnectDeadline {
                pump(0.05)
            }
            check(NSScreen.screens.count == initialScreens && screenChanges > changesBeforeDisconnect,
                  "virtual display disconnected and AppKit notified")
            check(hosting.window === modelWindow && modelWindow.windowNumber == -1 &&
                  object_getIvar(item, fWindowIvar) == nil && object_getIvar(item, cgsIvar) == nil,
                  "display disconnect creates no native status resources")

            let mainScreen = NSScreen.screens.first!
            let mainScale = Int32(mainScreen.backingScaleFactor)
            let mainFrame = NSRect(x: mainScreen.frame.minX + 400, y: mainScreen.frame.maxY - 80, width: 110, height: 48)
            _ = mak4_status_transition_pixels(receiver, wid, 0)
            let mainLayout = "[{\"window\":\(wid),\"frame\":\"\(NSStringFromRect(mainFrame))\",\"cell\":\"{110, 48}\",\"visible\":true,\"scale\":\(mainScale)}]"
            check(run("remote-layout", mainLayout).hasPrefix("PASS:"), "slot layout after display disconnect")
            pump(0.1)
            check(modelWindow.frame == mainFrame, "model frame matches main display slot after disconnect")
            check(repaintBeta(), "control action repaints after display disconnect")
            print("PASS: retired SwiftUI display disconnect")
        }

        // 4. Other event types after transition
        check(run("remote-input", "\(wid) 3 55 24 2.0 0 0 1 1 524288 0 -").hasPrefix("PASS:"), "rightMouseDown")
        check(run("remote-input", "\(wid) 25 55 24 2.1 0 0 1 2 524288 0 -").hasPrefix("PASS:"), "otherMouseDown")
        check(run("remote-input", "\(wid) 5 55 24 2.2 0 0 1 0 0 0 -").hasPrefix("PASS:"), "mouseMoved")
        check(run("remote-input", "\(wid) 6 56 24 2.3 0 0 1 0 0 0 -").hasPrefix("PASS:"), "mouseDragged")
        check(run("remote-input", "\(wid) 22 55 24 2.4 2.5 -1.5 1 0 0 0 -").hasPrefix("PASS:"), "2D scrollWheel")
        pump(0.05)
        check(hosting.rightDown >= 1 && hosting.otherDown >= 1 && hosting.moved >= 1 &&
              hosting.dragged >= 1 && hosting.scrollCount >= 1 &&
              hosting.lastDeltaY > 2.0 && hosting.lastDeltaX < -1.0,
              "Other event types delivered to SwiftUI hosting view after transition")

        if live || display {
            typealias SpaceFn = @convention(c) () -> UInt64
            guard let symbol = dlsym(handle, "mak4_native_space") else {
                check(false, "native Space query available")
                return
            }
            let space = unsafeBitCast(symbol, to: SpaceFn.self)
            let transition = FullscreenTransition()
            let validate: (String) -> Bool = { stage in
                let deadline = Date().addingTimeInterval(2)
                var placed = false
                repeat {
                    placed = mak4_status_transition_state(stage == "fullscreen" ? 1 : 0, space()) != 0
                    if !placed { pump(0.05) }
                } while !placed && Date() < deadline
                guard placed else { return false }
                guard hosting.window === modelWindow && modelWindow.windowNumber == -1 &&
                    object_getIvar(item, fWindowIvar) == nil && object_getIvar(item, cgsIvar) == nil else {
                    fputs("native status resources returned during \(stage)\n", stderr)
                    return false
                }
                guard let screen = NSScreen.screens.first else { return false }
                let pixelScale = Int32(screen.backingScaleFactor)
                let expectedFrame = display ? NSRect(x: screen.frame.minX + 400,
                    y: screen.frame.maxY - 80, width: 110, height: 48) :
                    NSRect(x: 400, y: 820, width: 110, height: 48)
                _ = mak4_status_transition_pixels(receiver, wid, 0)
                let layout = display ? "[{\"window\":\(wid),\"frame\":\"\(NSStringFromRect(expectedFrame))\",\"cell\":\"{110, 48}\",\"visible\":true,\"scale\":\(pixelScale)}]" : layout3
                guard run("remote-layout", layout).hasPrefix("PASS:") else { return false }
                pump(0.1)
                guard modelWindow.frame == expectedFrame,
                    let metadata = axFn(hosting, 0) as? [String: Any],
                    let currentControls = metadata["axControls"] as? [[String: Any]] else { return false }
                let before = state.beta
                for control in currentControls {
                    guard let label = control["label"] as? String, label.hasPrefix("B"),
                        let identity = control["id"] as? String else { continue }
                    guard run("remote-ax", "\(wid) \(identity)").hasPrefix("PASS:") else { return false }
                    pump(0.05)
                    break
                }
                guard state.beta == before + 1 else {
                    fputs("SwiftUI control failed after \(stage) transition\n", stderr)
                    return false
                }
                if display {
                    let pixelsDeadline = Date().addingTimeInterval(2)
                    var pixels = false
                    repeat {
                        pump(0.05)
                        pixels = mak4_status_transition_pixels(receiver, wid, pixelScale) != 0
                    } while !pixels && Date() < pixelsDeadline
                    guard pixels else {
                        fputs("SwiftUI frame publication failed after \(stage)\n\(run("verify", ""))", stderr)
                        return false
                    }
                }
                print("PASS: SwiftUI unbacked model, geometry and action after live \(stage) transition")

                return true
            }
            if live {
                check(transition.run(space: { space() }, validate: validate),
                    "live SwiftUI fullscreen Space round trip")
                check(transition.restored, "original Space and foreground restored")
            } else {
                let probe = URL(fileURLWithPath: CommandLine.arguments[2])
                    .deletingLastPathComponent().appendingPathComponent("display-mode-probe").path
                check(displayRoundTrip(probe: probe, scale: scale, validate: validate),
                    "live SwiftUI display mode round trip, window frames and foreground restored")
            }

        }

        // 5. Restore to native NSStatusBarWindow with continuous NSWindow identity
        check(run("restore", "").hasPrefix("PASS:"), "restore")
        pump(0.05)
        check(hosting.window === modelWindow, "restored window keeps exact NSWindow identity")
        check(modelWindow.windowNumber > 0, "restored window has real WindowServer windowNumber")
        check(object_getIvar(item, fWindowIvar) != nil && object_getIvar(item, cgsIvar) != nil,
              "native _fWindow and _cgsItem restored")
        let nativeLayout = class_getInstanceMethod(NSWindow.self,
            NSSelectorFromString("_changeWindowFrameFromConstraintsIfNecessary"))!
        let restoredImplementation = method_getImplementation(nativeLayout)
        check(run("set", tmp.path).hasPrefix("PASS:"), "second retirement")
        check(hosting.window === modelWindow && modelWindow.windowNumber == -1,
              "second retirement preserves unbacked model identity")
        check(method_getImplementation(nativeLayout) != restoredImplementation,
              "native layout gate reinstalls")
        check(run("remote-status-layout", "\(getpid()) 1000 800 48 1").hasPrefix("PASS:"),
              "second panel layout")
        let secondIdentity = (stateFn(item) as! [String: Any])["identity"] as! UInt64
        let secondLayout = "[{\"window\":\(secondIdentity),\"frame\":\"{{400, 820}, {110, 48}}\",\"cell\":\"{110, 48}\",\"visible\":true,\"scale\":2}]"
        check(run("remote-layout", secondLayout).hasPrefix("PASS:"), "second slot layout")
        pump(0.1)
        check(modelWindow.frame == NSRect(x: 400, y: 820, width: 110, height: 48),
              "second retired model keeps panel geometry through layout")
        check(run("restore", "").hasPrefix("PASS:"), "second restoration")
        check(method_getImplementation(nativeLayout) == restoredImplementation,
              "native layout implementation restored")
        check(hosting.window === modelWindow && modelWindow.windowNumber > 0,
              "second restoration preserves native model identity")
        NSStatusBar.system.removeStatusItem(item)
        print("PASS: SwiftUI windowless creation, multi-control AX/Tab navigation, Space/display transitions, extended events and native restoration")
    }
}
