// Clickable buttons for the chosen device's physical buttons (only those it has),
// laid out roughly like the device: shoulders on top, D-pad left, ABXY right,
// Select/Start/Menu in the middle, extras below. Mouse down = press, mouse up =
// release; right-click latches (filled) until the button is clicked again. Keyboard
// presses (Instance.handleKey) light the same buttons.
import AppKit
import SwiftUI

struct ControllerPanel: View {
    @ObservedObject var instance: Instance
    static let width: CGFloat = 330

    var body: some View {
        VStack(spacing: 16) {
            HStack(spacing: 6) {
                pad("L2", .shoulder); pad("L1", .shoulder)
                Spacer(minLength: 0)
                pad("R1", .shoulder); pad("R2", .shoulder)
            }
            HStack(alignment: .center, spacing: 0) {
                dpad
                Spacer(minLength: 0)
                VStack(spacing: 8) { pad("MENU", .pill); pad("HOME", .pill) }
                Spacer(minLength: 0)
                abxy
            }
            HStack(spacing: 10) { pad("SELECT", .pill); pad("START", .pill) }
            let extras = ["L3", "R3", "L4", "R4"].filter { instance.button($0) != nil }
            if !extras.isEmpty {
                HStack(spacing: 8) { ForEach(extras, id: \.self) { pad($0, .small) } }
            }
            HStack(spacing: 8) {
                pad("MINUS", .small); pad("PLUS", .small)
                Spacer(minLength: 0)
                pad("POWER", .small)
            }
            Text("Right-click a button to hold it; click it again to let go.")
                .font(.caption).foregroundStyle(.secondary)
        }
        .padding(14)
        .frame(width: ControllerPanel.width)
        .background(RoundedRectangle(cornerRadius: 14).fill(Color(nsColor: .controlBackgroundColor)))
        .overlay(RoundedRectangle(cornerRadius: 14).stroke(Color(nsColor: .separatorColor)))
    }

    private var dpad: some View {
        VStack(spacing: 2) {
            pad("UP", .arrow)
            HStack(spacing: 30) { pad("LEFT", .arrow); pad("RIGHT", .arrow) }
            pad("DOWN", .arrow)
        }
    }

    private var abxy: some View {
        VStack(spacing: 0) {
            pad("X", .face)
            HStack(spacing: 34) { pad("Y", .face); pad("A", .face) }
            pad("B", .face)
        }
    }

    @ViewBuilder
    private func pad(_ token: String, _ kind: PadButton.Kind) -> some View {
        if let b = instance.button(token) {
            PadButton(button: b, kind: kind, instance: instance)
        }
    }
}

struct PadButton: View {
    enum Kind { case face, arrow, shoulder, pill, small }
    let button: PanelButton
    let kind: Kind
    @ObservedObject var instance: Instance

    var body: some View {
        let held = instance.lit.contains(button.button)
        let latched = instance.latched.contains(button.button)
        let fill: Color = latched ? .accentColor : held ? Color.accentColor.opacity(0.55) : Color(nsColor: .controlColor)
        ZStack {
            shape.fill(fill)
            shape.stroke(latched ? Color.accentColor : Color(nsColor: .separatorColor), lineWidth: latched ? 2 : 1)
            label.foregroundStyle(held || latched ? Color.white : Color.primary)
        }
        .frame(width: size.width, height: size.height)
        .overlay(MouseCatcher(instanceID: instance.loop.instanceID, token: button.button,
                              down: { instance.mouseDown(button) }, up: { instance.mouseUp(button) },
                              right: { instance.toggleLatch(button) }))
        .help(help)
    }

    private var help: String {
        var s = "\(button.label): key \(button.key). Right-click to hold."
        if button.button == "POWER" { s += " Tap: sleep / wake. Hold 1 s: power off." }
        return s
    }

    private var shape: AnyShape {
        switch kind {
        case .face: AnyShape(Circle())
        case .arrow: AnyShape(RoundedRectangle(cornerRadius: 6))
        default: AnyShape(Capsule())
        }
    }

    private var size: CGSize {
        switch kind {
        case .face: CGSize(width: 40, height: 40)
        case .arrow: CGSize(width: 38, height: 38)
        case .shoulder: CGSize(width: 64, height: 28)
        case .pill: CGSize(width: 72, height: 26)
        case .small: CGSize(width: 58, height: 26)
        }
    }

    @ViewBuilder private var label: some View {
        switch button.button {
        case "UP": Image(systemName: "arrowtriangle.up.fill")
        case "DOWN": Image(systemName: "arrowtriangle.down.fill")
        case "LEFT": Image(systemName: "arrowtriangle.left.fill")
        case "RIGHT": Image(systemName: "arrowtriangle.right.fill")
        case "POWER": Label("Power", systemImage: "power").labelStyle(.iconOnly).font(.system(size: 13, weight: .semibold))
        default: Text(button.label).font(.system(size: kind == .face ? 15 : 12, weight: .semibold))
        }
    }
}

/// Transparent AppKit view on top of a button: SwiftUI has no separate mouse-down /
/// mouse-up / right-click callbacks.
struct MouseCatcher: NSViewRepresentable {
    let instanceID: String
    let token: String
    let down: () -> Void
    let up: () -> Void
    let right: () -> Void

    func makeNSView(context: Context) -> CatcherView { CatcherView() }

    func updateNSView(_ v: CatcherView, context: Context) {
        v.down = down
        v.up = up
        v.right = right
        v.register(key: "\(instanceID)/\(token)")
    }

    final class CatcherView: NSView {
        var down: (() -> Void)?
        var up: (() -> Void)?
        var right: (() -> Void)?
        private var key: String?
        /// "<instance>/<token>" → view, so DebugControl can click buttons by name.
        @MainActor static var registry: [String: WeakView] = [:]
        struct WeakView { weak var view: CatcherView? }

        func register(key k: String) {
            guard k != key else { return }
            if let old = key, CatcherView.registry[old]?.view === self { CatcherView.registry[old] = nil }
            key = k
            CatcherView.registry[k] = WeakView(view: self)
        }

        override func acceptsFirstMouse(for event: NSEvent?) -> Bool { true }
        private var controlClick = false
        // Control-click = right-click (latch), as elsewhere on the Mac
        override func mouseDown(with event: NSEvent) {
            controlClick = event.modifierFlags.contains(.control)
            if controlClick { right?() } else { down?() }
        }
        override func mouseUp(with event: NSEvent) {
            if controlClick { controlClick = false } else { up?() }
        }
        override func rightMouseDown(with event: NSEvent) { right?() }
    }
}
