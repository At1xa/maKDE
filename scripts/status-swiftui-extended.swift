// Extended SwiftUI status-item probe: windowless creation, multi-control AX/Tab,
// Space/display/scale/appearance/topology transitions, extended events, native restore.
import AppKit
import SwiftUI

final class ExtendedState: ObservableObject {
    @Published var alpha = 0; @Published var beta = 0
    @Published var toggled = false; @Published var open = false
}

struct ExtendedContent: View {
    @ObservedObject var state: ExtendedState
    var body: some View {
        HStack(spacing: 4) {
            Button("A\(state.alpha)") { state.alpha += 1; state.open.toggle() }
                .buttonStyle(.plain)
                .popover(isPresented: $state.open, arrowEdge: .bottom) { Text("SwiftUI extended probe").padding(12) }
            Button("B\(state.beta)") { state.beta += 1 }.buttonStyle(.plain)
            Toggle("T", isOn: $state.toggled).toggleStyle(.checkbox)
        }.padding(.horizontal, 4)
    }
}

final class TrackingHostingView<Content: View>: NSHostingView<Content> {
    var rightDown = 0, otherDown = 0, moved = 0, dragged = 0, scrollCount = 0, keyDowns = 0, backingChanges = 0
    var lastDeltaX: CGFloat = 0, lastDeltaY: CGFloat = 0
    override func rightMouseDown(with e: NSEvent) { rightDown += 1; super.rightMouseDown(with: e) }
    override func otherMouseDown(with e: NSEvent) { otherDown += 1; super.otherMouseDown(with: e) }
    override func mouseMoved(with e: NSEvent) { moved += 1; super.mouseMoved(with: e) }
    override func mouseDragged(with e: NSEvent) { dragged += 1; super.mouseDragged(with: e) }
    override func scrollWheel(with e: NSEvent) { scrollCount += 1; lastDeltaX = e.deltaX; lastDeltaY = e.deltaY; super.scrollWheel(with: e) }
    override func keyDown(with e: NSEvent) { keyDowns += 1; super.keyDown(with: e) }
    override func viewDidChangeBackingProperties() { backingChanges += 1; super.viewDidChangeBackingProperties() }
}

func check(_ cond: Bool, _ msg: String) { if !cond { fputs("FAIL: \(msg)\n", stderr); exit(1) } }

func pump(_ seconds: TimeInterval = 0.05) {
    let deadline = Date().addingTimeInterval(seconds)
    while Date() < deadline {
        if let e = NSApp.nextEvent(matching: .any, until: Date().addingTimeInterval(0.01), inMode: .default, dequeue: true) {
            NSApp.sendEvent(e)
        }
    }
}

func waitUntil(_ seconds: TimeInterval, _ step: TimeInterval = 0.05, _ cond: () -> Bool) -> Bool {
    let deadline = Date().addingTimeInterval(seconds)
    while !cond() && Date() < deadline { pump(step) }
    return cond()
}

final class FullscreenTransition: NSObject, NSWindowDelegate {
    private(set) var restored = false
    private var entered = false, exited = false, failed = false
    func windowDidEnterFullScreen(_ n: Notification) { entered = true }
    func windowDidExitFullScreen(_ n: Notification) { exited = true }
    func windowDidFailToEnterFullScreen(_ w: NSWindow) { failed = true }
    func windowDidFailToExitFullScreen(_ w: NSWindow) { failed = true }
    private func wait(_ cond: () -> Bool) -> Bool { waitUntil(8, 0.01) { cond() || self.failed } && cond() && !failed }

    func run(space: () -> UInt64, validate: (String) -> Bool) -> Bool {
        let previous = NSWorkspace.shared.frontmostApplication, initialSpace = space()
        let window = NSWindow(contentRect: NSRect(x: 200, y: 200, width: 480, height: 300),
            styleMask: [.titled, .closable, .resizable], backing: .buffered, defer: true)
        window.title = "mak4 SwiftUI retirement fixture"; window.isReleasedWhenClosed = false
        window.collectionBehavior = [.fullScreenPrimary]; window.delegate = self
        defer {
            if window.styleMask.contains(.fullScreen) { failed = false; window.toggleFullScreen(nil); _ = wait { self.exited } }
            window.close(); NSApp.setActivationPolicy(.prohibited); previous?.activate(options: [])
            restored = wait {
                space() == initialSpace && (previous == nil || previous!.isTerminated ||
                    NSWorkspace.shared.frontmostApplication?.processIdentifier == previous!.processIdentifier)
            }
        }
        guard initialSpace != 0 else { return false }
        NSApp.setActivationPolicy(.regular); NSApp.activate(ignoringOtherApps: true); window.makeKeyAndOrderFront(nil)
        guard wait({ NSApp.isActive && window.isKeyWindow && window.isOnActiveSpace }) else {
            fputs("fullscreen fixture did not become active\n", stderr); return false
        }
        window.toggleFullScreen(nil)
        guard wait({ self.entered && space() != initialSpace && space() != 0 }) else {
            fputs("fullscreen fixture did not enter a new Space\n", stderr); return false
        }
        print("live fullscreen Space=\(space()) from=\(initialSpace)"); pump(0.1)
        guard validate("fullscreen") else { return false }
        window.toggleFullScreen(nil)
        guard wait({ self.exited && space() == initialSpace }) else {
            fputs("fullscreen fixture did not return to its original Space\n", stderr); return false
        }
        pump(0.1); return validate("desktop")
    }
}

func displayRoundTrip(probe: String, scale: Bool, validate: (String) -> Bool) -> Bool {
    guard let screen = NSScreen.screens.first else { return false }
    let original = screen.frame, originalScale = screen.backingScaleFactor
    let window = NSWindow(contentRect: NSRect(x: 120, y: 120, width: 480, height: 300),
        styleMask: [.titled, .resizable, .closable], backing: .buffered, defer: true)
    window.title = "mak4 display restoration fixture"; window.isReleasedWhenClosed = false; window.orderFrontRegardless()
    let savedFrame = window.frame
    var changedMode = false
    let observer = NotificationCenter.default.addObserver(forName: NSApplication.didChangeScreenParametersNotification, object: nil, queue: .main) { _ in
        if NSScreen.screens.first?.frame != original || NSScreen.screens.first?.backingScaleFactor != originalScale { changedMode = true }
        else if changedMode { window.setFrame(NSRect(x: 200, y: 160, width: 420, height: 280), display: true) }
    }
    defer { NotificationCenter.default.removeObserver(observer); window.close() }
    let previous = NSWorkspace.shared.frontmostApplication?.processIdentifier
    let process = Process()
    process.executableURL = URL(fileURLWithPath: probe)
    process.arguments = (scale ? ["--scale"] : []) + ["1", "/bin/sleep", "5"]
    do { try process.run() } catch { fputs("display probe launch failed: \(error)\n", stderr); return false }
    defer { if process.isRunning { process.terminate() }; while process.isRunning { pump(0.05) } }
    _ = waitUntil(8) { !process.isRunning || NSScreen.screens.first?.frame != original || NSScreen.screens.first?.backingScaleFactor != originalScale }
    guard process.isRunning, let changed = NSScreen.screens.first?.frame,
        changed != original || NSScreen.screens.first?.backingScaleFactor != originalScale else { return false }
    if scale && NSScreen.screens.first?.backingScaleFactor == originalScale { return false }
    print("live display frame \(original) -> \(changed), scale \(originalScale) -> \(NSScreen.screens.first!.backingScaleFactor)")
    guard validate("display-mode") else { return false }
    window.setFrame(NSRect(x: 200, y: 160, width: 420, height: 280), display: true)
    guard window.frame != savedFrame else { return false }
    _ = waitUntil(12) { !process.isRunning }
    guard !process.isRunning, process.terminationStatus == 0 else { return false }
    pump(0.2)
    guard window.frame == savedFrame, NSScreen.screens.first?.frame == original,
        NSScreen.screens.first?.backingScaleFactor == originalScale,
        NSWorkspace.shared.frontmostApplication?.processIdentifier == previous else { return false }
    return validate("display-restored")
}

@_silgen_name("mak4_status_pixels_listen") func mak4_status_pixels_listen(_ s: UnsafePointer<CChar>, _ p: UnsafeMutablePointer<mach_port_t>) -> kern_return_t
@_silgen_name("mak4_status_pixels_close") func mak4_status_pixels_close(_ p: mach_port_t)
@_silgen_name("mak4_status_transition_state") func mak4_status_transition_state(_ f: Int32, _ s: UInt64) -> Int32
@_silgen_name("mak4_status_transition_pixels") func mak4_status_transition_pixels(_ p: mach_port_t, _ id: UInt64, _ s: Int32) -> Int32
@_silgen_name("mak4_status_transition_text_pixels") func mak4_status_transition_text_pixels() -> Int32
@_silgen_name("mak4_status_transition_pixel_hash") func mak4_status_transition_pixel_hash() -> UInt64
@_silgen_name("mak4_status_transition_pixel_sequence") func mak4_status_transition_pixel_sequence() -> UInt64

typealias CallFn = @convention(c) (UnsafePointer<CChar>, UnsafePointer<CChar>) -> UnsafePointer<CChar>?
typealias StateFn = @convention(c) (AnyObject) -> AnyObject?
typealias AxFn = @convention(c) (AnyObject, Int32) -> AnyObject?

@main struct SwiftUIExtendedProbe {
    static func main() throws {
        let mode = CommandLine.arguments.count == 4 ? CommandLine.arguments[3] : ""
        let live = mode == "--fullscreen", appearance = mode == "--appearance", topology = mode == "--topology"
        let repaint = mode == "--repaint", scale = mode == "--scale", display = scale || mode == "--display"
        guard CommandLine.arguments.count == 3 || live || display || repaint || appearance || topology else {
            fputs("usage: status-swiftui-extended STATUS_TEST_DYLIB AX_REQUESTER [--fullscreen|--display|--scale|--repaint|--appearance|--topology]\n", stderr)
            exit(2)
        }
        let app = NSApplication.shared; app.setActivationPolicy(.prohibited); app.finishLaunching()
        let ch = ProcessInfo.processInfo.environment["MAK4_PANEL_CHANNEL"] ?? "swiftui-extended"
        var receiver: mach_port_t = 0
        check("org.mak4.panel.status-pixels.\(ch)".withCString { mak4_status_pixels_listen($0, &receiver) } == KERN_SUCCESS, "pixel receiver listen")
        defer { mak4_status_pixels_close(receiver) }
        let tmp = URL(fileURLWithPath: NSTemporaryDirectory()).appendingPathComponent("mak4-swiftui-ext-\(getpid())")
        try FileManager.default.createDirectory(at: tmp, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: tmp) }
        try "{\"location\":\"top\",\"integrated\":true,\"thickness\":48,\"customViews\":true}"
            .write(to: tmp.appendingPathComponent("bar.json"), atomically: true, encoding: .utf8)

        guard let handle = dlopen(CommandLine.arguments[1], RTLD_NOW | RTLD_LOCAL),
              let sym = dlsym(handle, "mak4_menubar_status_call"),
              let stateSym = dlsym(handle, "mak4_status_lifecycle_state"),
              let axSym = dlsym(handle, "mak4_status_accessibility") else {
            fputs("FAIL: cannot load status test dylib\n", stderr); exit(1)
        }
        let call = unsafeBitCast(sym, to: CallFn.self)
        let stateFn = unsafeBitCast(stateSym, to: StateFn.self)
        let axFn = unsafeBitCast(axSym, to: AxFn.self)
        func run(_ v: String, _ a: String) -> String { v.withCString { vp in a.withCString { ap in call(vp, ap).map { String(cString: $0) } ?? "" } } }
        func slot(_ id: UInt64, _ r: NSRect, _ sc: Int32) -> String {
            "[{\"window\":\(id),\"frame\":\"\(NSStringFromRect(r))\",\"cell\":\"{110, 48}\",\"visible\":true,\"scale\":\(sc)}]"
        }

        check(run("set", tmp.path).hasPrefix("PASS:"), "initial set")
        let state = ExtendedState()
        let hosting = TrackingHostingView(rootView: ExtendedContent(state: state))
        hosting.frame = NSRect(x: 0, y: 0, width: 110, height: 22)
        let item = NSStatusBar.system.statusItem(withLength: 110)
        item.view = hosting; pump(0.1)
        guard let modelWindow = hosting.window else { check(false, "SwiftUI hosting view must get paused unbacked modelWindow"); exit(1) }
        let fWindowIvar = class_getInstanceVariable(NSStatusItem.self, "_fWindow")!
        let cgsIvar = class_getInstanceVariable(NSStatusItem.self, "_cgsItem")!
        func isUnbacked() -> Bool {
            hosting.window === modelWindow && modelWindow.windowNumber == -1 &&
                object_getIvar(item, fWindowIvar) == nil && object_getIvar(item, cgsIvar) == nil
        }
        check(isUnbacked(), "SwiftUI modelWindow must be unbacked (windowNumber == -1)")

        let requester = Process()
        requester.executableURL = URL(fileURLWithPath: CommandLine.arguments[2])
        requester.arguments = [String(getpid())]; try requester.run()
        while requester.isRunning { pump(0.01) }
        check(requester.terminationStatus == 0, "external AX request")
        check(run("set", tmp.path).hasPrefix("PASS:"), "republish set"); pump(0.1)
        guard let record = stateFn(item) as? [String: Any], let wid = record["identity"] as? UInt64,
              let axDesc = axFn(hosting, 0) as? [String: Any], let controls = axDesc["axControls"] as? [[String: Any]] else {
            check(false, "SwiftUI record and axControls published"); exit(1)
        }
        check(controls.count >= 3, "Expected >=3 SwiftUI controls (2 buttons + toggle), got \(controls.count)")
        check(run("remote-status-layout", "\(getpid()) 1000 800 48 1").hasPrefix("PASS:"), "panel layout")
        check(run("remote-layout", slot(wid, NSRect(x: 300, y: 800, width: 110, height: 48), 2)).hasPrefix("PASS:"), "place slot 1")
        pump(0.05)

        for ctrl in controls {
            let cid = ctrl["id"] as! String
            check(run("remote-ax", "\(wid) \(cid)").hasPrefix("PASS:"), "remote-ax \(cid)"); pump(0.05)
        }
        check(state.alpha >= 1 && state.beta >= 1 && state.toggled,
              "All 3 SwiftUI controls activated independently (a=\(state.alpha) b=\(state.beta) t=\(state.toggled))")
        state.open = false; pump(0.05)

        func repaintBeta() -> Bool {
            _ = mak4_status_transition_pixels(receiver, wid, 0)
            let seq = mak4_status_transition_pixel_sequence()
            let beta = controls.first { ($0["label"] as? String)?.hasPrefix("B") == true }!
            let before = state.beta
            guard run("remote-ax", "\(wid) \(beta["id"] as! String)").hasPrefix("PASS:") else { return false }
            _ = waitUntil(2) { _ = mak4_status_transition_pixels(receiver, wid, 0); return mak4_status_transition_pixel_sequence() > seq }
            return state.beta == before + 1 && mak4_status_transition_pixel_sequence() > seq
        }
        if repaint {
            check(repaintBeta(), "initial accessibility action repaints")
            check(mak4_status_transition_text_pixels() != 0, "SwiftUI button text appears in published pixels")
        }

        let alphaBefore = state.alpha, betaBefore = state.beta
        for (i, (code, hex)) in [(48, "09"), (49, "20"), (48, "09"), (49, "20")].enumerated() {
            let t = String(format: "%.1f", 1.0 + Double(i) * 0.1)
            check(run("remote-input", "\(wid) 10 10 24 \(t) 0 0 1 0 0 \(code) \(hex)").hasPrefix("PASS:"), "key down \(i)")
            check(run("remote-input", "\(wid) 11 10 24 \(t) 0 0 1 0 0 \(code) \(hex)").hasPrefix("PASS:"), "key up \(i)")
        }
        pump(0.05)
        check(state.alpha == alphaBefore + 1 && state.beta == betaBefore + 1, "Tab+Space navigated across SwiftUI controls")
        state.open = false; pump(0.05)
        if repaint { check(repaintBeta(), "accessibility action repaints after keyboard navigation") }

        check(run("remote-layout", slot(wid, NSRect(x: 600, y: 700, width: 110, height: 48), 1)).hasPrefix("PASS:"), "transition slot 2 (1x)")
        NSWorkspace.shared.notificationCenter.post(name: NSWorkspace.activeSpaceDidChangeNotification, object: NSWorkspace.shared)
        pump(0.1)
        check(modelWindow.frame.origin.x == 600 && modelWindow.frame.origin.y == 700, "modelWindow followed display/Space transition")
        let layout3 = slot(wid, NSRect(x: 400, y: 820, width: 110, height: 48), 2)
        check(run("remote-layout", layout3).hasPrefix("PASS:"), "transition slot 3 (2x)"); pump(0.1)
        check(modelWindow.windowNumber == -1, "still unbacked after Space/display transitions")

        if appearance {
            let saved = modelWindow.appearance
            defer { modelWindow.appearance = saved }
            for name: NSAppearance.Name in [.aqua, .darkAqua, .aqua] {
                _ = mak4_status_transition_pixels(receiver, wid, 0)
                let before = mak4_status_transition_pixel_sequence(), prevHash = mak4_status_transition_pixel_hash()
                modelWindow.appearance = NSAppearance(named: name)
                _ = waitUntil(2) { _ = mak4_status_transition_pixels(receiver, wid, 0); return mak4_status_transition_pixel_sequence() > before }
                check(hosting.effectiveAppearance.bestMatch(from: [.aqua, .darkAqua]) == name, "retired SwiftUI inherits \(name.rawValue)")
                check(mak4_status_transition_pixel_sequence() > before, "appearance change republishes SwiftUI pixels")
                check(mak4_status_transition_pixel_hash() != prevHash, "appearance changes published pixel contents")
                check(mak4_status_transition_text_pixels() != 0, "appearance change preserves SwiftUI text")
                check(isUnbacked(), "appearance change creates no native status resources")
                check(repaintBeta(), "control action repaints after appearance change")
                print("PASS: retired SwiftUI appearance \(name.rawValue)")
            }
            modelWindow.appearance = saved; pump(0.1)
            check(modelWindow.appearance === saved, "original window appearance restored")
        }

        if topology {
            guard let descCls = NSClassFromString("CGVirtualDisplayDescriptor") as? NSObject.Type,
                  let dispCls = NSClassFromString("CGVirtualDisplay") as? NSObject.Type,
                  let modeCls = NSClassFromString("CGVirtualDisplayMode") as? NSObject.Type,
                  let settCls = NSClassFromString("CGVirtualDisplaySettings") as? NSObject.Type else {
                check(false, "CGVirtualDisplay classes available"); return
            }
            let initialScreens = NSScreen.screens.count; var screenChanges = 0
            let token = NotificationCenter.default.addObserver(forName: NSApplication.didChangeScreenParametersNotification, object: nil, queue: .main) { _ in screenChanges += 1 }
            defer { NotificationCenter.default.removeObserver(token) }
            let desc = descCls.init()
            desc.setValue("mak4-swiftui-topology", forKey: "name"); desc.setValue(1280, forKey: "maxPixelsWide")
            desc.setValue(720, forKey: "maxPixelsHigh"); desc.setValue(NSValue(size: NSSize(width: 300, height: 170)), forKey: "sizeInMillimeters")
            desc.setValue(0x1234, forKey: "productID"); desc.setValue(0x5678, forKey: "vendorID"); desc.setValue(1, forKey: "serialNum")
            typealias InitDispFn = @convention(c) (UnsafeMutableRawPointer, Selector, AnyObject) -> Unmanaged<AnyObject>?
            typealias ApplyFn = @convention(c) (AnyObject, Selector, AnyObject) -> ObjCBool
            let initSel = NSSelectorFromString("initWithDescriptor:"), applySel = NSSelectorFromString("applySettings:")
            let allocObj = (dispCls as AnyObject).perform(NSSelectorFromString("alloc"))!
            var vDisp: AnyObject? = unsafeBitCast(class_getMethodImplementation(dispCls, initSel)!, to: InitDispFn.self)(allocObj.toOpaque(), initSel, desc)?.takeRetainedValue()
            defer { vDisp = nil }
            check(vDisp != nil, "CGVirtualDisplay created")
            let vMode = modeCls.init(); vMode.setValue(1280, forKey: "width"); vMode.setValue(720, forKey: "height"); vMode.setValue(60.0, forKey: "refreshRate")
            let sett = settCls.init(); sett.setValue([vMode], forKey: "modes"); sett.setValue(0, forKey: "hiDPI")
            check(unsafeBitCast(class_getMethodImplementation(dispCls, applySel)!, to: ApplyFn.self)(vDisp!, applySel, sett).boolValue, "CGVirtualDisplay settings applied")
            check(waitUntil(3) { NSScreen.screens.count == initialScreens + 1 && screenChanges >= 1 }, "virtual display connected and AppKit notified")
            check(isUnbacked(), "display connect creates no native status resources")
            let vScreen = NSScreen.screens.last!
            let vFrame = NSRect(x: vScreen.frame.minX + 200, y: vScreen.frame.maxY - 80, width: 110, height: 48)
            _ = mak4_status_transition_pixels(receiver, wid, 0)
            check(run("remote-layout", slot(wid, vFrame, Int32(vScreen.backingScaleFactor))).hasPrefix("PASS:"), "slot layout on connected display")
            pump(0.1); check(modelWindow.frame == vFrame, "model frame matches connected display slot")
            check(repaintBeta(), "control action repaints on connected display"); print("PASS: retired SwiftUI display connect")
            let changesBefore = screenChanges; vDisp = nil
            check(waitUntil(3) { NSScreen.screens.count == initialScreens && screenChanges > changesBefore }, "virtual display disconnected and AppKit notified")
            check(isUnbacked(), "display disconnect creates no native status resources")
            let mainScreen = NSScreen.screens.first!
            let mainFrame = NSRect(x: mainScreen.frame.minX + 400, y: mainScreen.frame.maxY - 80, width: 110, height: 48)
            _ = mak4_status_transition_pixels(receiver, wid, 0)
            check(run("remote-layout", slot(wid, mainFrame, Int32(mainScreen.backingScaleFactor))).hasPrefix("PASS:"), "slot layout after display disconnect")
            pump(0.1); check(modelWindow.frame == mainFrame, "model frame matches main display slot after disconnect")
            check(repaintBeta(), "control action repaints after display disconnect"); print("PASS: retired SwiftUI display disconnect")
        }

        for (arg, label) in [
            ("\(wid) 3 55 24 2.0 0 0 1 1 524288 0 -", "rightMouseDown"),
            ("\(wid) 25 55 24 2.1 0 0 1 2 524288 0 -", "otherMouseDown"),
            ("\(wid) 5 55 24 2.2 0 0 1 0 0 0 -", "mouseMoved"),
            ("\(wid) 6 56 24 2.3 0 0 1 0 0 0 -", "mouseDragged"),
            ("\(wid) 22 55 24 2.4 2.5 -1.5 1 0 0 0 -", "2D scrollWheel")
        ] { check(run("remote-input", arg).hasPrefix("PASS:"), label) }
        pump(0.05)
        check(hosting.rightDown >= 1 && hosting.otherDown >= 1 && hosting.moved >= 1 && hosting.dragged >= 1 &&
              hosting.scrollCount >= 1 && hosting.lastDeltaY > 2.0 && hosting.lastDeltaX < -1.0,
              "Other event types delivered to SwiftUI hosting view after transition")

        if live || display {
            typealias SpaceFn = @convention(c) () -> UInt64
            guard let symbol = dlsym(handle, "mak4_native_space") else { check(false, "native Space query available"); return }
            let space = unsafeBitCast(symbol, to: SpaceFn.self)
            let validate: (String) -> Bool = { stage in
                guard waitUntil(2) { mak4_status_transition_state(stage == "fullscreen" ? 1 : 0, space()) != 0 } else { return false }
                guard isUnbacked() else { fputs("native status resources returned during \(stage)\n", stderr); return false }
                guard let screen = NSScreen.screens.first else { return false }
                let pixelScale = Int32(screen.backingScaleFactor)
                let expectedFrame = display ? NSRect(x: screen.frame.minX + 400, y: screen.frame.maxY - 80, width: 110, height: 48)
                                            : NSRect(x: 400, y: 820, width: 110, height: 48)
                _ = mak4_status_transition_pixels(receiver, wid, 0)
                guard run("remote-layout", display ? slot(wid, expectedFrame, pixelScale) : layout3).hasPrefix("PASS:") else { return false }
                pump(0.1)
                guard modelWindow.frame == expectedFrame, let metadata = axFn(hosting, 0) as? [String: Any],
                      let curControls = metadata["axControls"] as? [[String: Any]] else { return false }
                let before = state.beta
                if let b = curControls.first(where: { ($0["label"] as? String)?.hasPrefix("B") == true }), let bid = b["id"] as? String {
                    guard run("remote-ax", "\(wid) \(bid)").hasPrefix("PASS:") else { return false }
                    pump(0.05)
                }
                guard state.beta == before + 1 else { fputs("SwiftUI control failed after \(stage) transition\n", stderr); return false }
                if display && !waitUntil(2) { mak4_status_transition_pixels(receiver, wid, pixelScale) != 0 } {
                    fputs("SwiftUI frame publication failed after \(stage)\n\(run("verify", ""))", stderr); return false
                }
                print("PASS: SwiftUI unbacked model, geometry and action after live \(stage) transition"); return true
            }
            if live {
                let transition = FullscreenTransition()
                check(transition.run(space: { space() }, validate: validate), "live SwiftUI fullscreen Space round trip")
                check(transition.restored, "original Space and foreground restored")
            } else {
                let probe = URL(fileURLWithPath: CommandLine.arguments[2]).deletingLastPathComponent().appendingPathComponent("display-mode-probe").path
                check(displayRoundTrip(probe: probe, scale: scale, validate: validate),
                      "live SwiftUI display mode round trip, window frames and foreground restored")
            }
        }

        check(run("restore", "").hasPrefix("PASS:"), "restore"); pump(0.05)
        check(hosting.window === modelWindow && modelWindow.windowNumber > 0, "restored window keeps exact NSWindow identity and WindowServer number")
        check(object_getIvar(item, fWindowIvar) != nil && object_getIvar(item, cgsIvar) != nil, "native _fWindow and _cgsItem restored")
        let nativeLayout = class_getInstanceMethod(NSWindow.self, NSSelectorFromString("_changeWindowFrameFromConstraintsIfNecessary"))!
        let restoredImpl = method_getImplementation(nativeLayout)
        check(run("set", tmp.path).hasPrefix("PASS:"), "second retirement")
        check(hosting.window === modelWindow && modelWindow.windowNumber == -1, "second retirement preserves unbacked model identity")
        check(method_getImplementation(nativeLayout) != restoredImpl, "native layout gate reinstalls")
        check(run("remote-status-layout", "\(getpid()) 1000 800 48 1").hasPrefix("PASS:"), "second panel layout")
        let secondId = (stateFn(item) as! [String: Any])["identity"] as! UInt64
        check(run("remote-layout", slot(secondId, NSRect(x: 400, y: 820, width: 110, height: 48), 2)).hasPrefix("PASS:"), "second slot layout")
        pump(0.1)
        check(modelWindow.frame == NSRect(x: 400, y: 820, width: 110, height: 48), "second retired model keeps panel geometry through layout")
        check(run("restore", "").hasPrefix("PASS:"), "second restoration")
        check(method_getImplementation(nativeLayout) == restoredImpl, "native layout implementation restored")
        check(hosting.window === modelWindow && modelWindow.windowNumber > 0, "second restoration preserves native model identity")
        NSStatusBar.system.removeStatusItem(item)
        print("PASS: SwiftUI windowless creation, multi-control AX/Tab navigation, Space/display transitions, extended events and native restoration")
    }
}
