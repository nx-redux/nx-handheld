// The window: toolbar (Device, Display, SD folder, Launch/Relaunch/Stop, Prepare SD
// card, Import from card…, key map), the screen next to the controller panel, and
// the log. The window sizes itself around this (windowResizability .contentSize).
import AppKit
import SwiftUI

struct ContentView: View {
    @ObservedObject var instance: Instance
    @ObservedObject var loop: LaunchLoop

    init(instance: Instance) {
        self.instance = instance
        loop = instance.loop
    }

    private var screenSize: CGSize {
        CGSize(width: (Double(instance.device.width) * instance.scale).rounded(),
               height: (Double(instance.device.height) * instance.scale).rounded())
    }

    private var contentWidth: CGFloat { max(screenSize.width + 12 + ControllerPanel.width, 900) }

    var body: some View {
        VStack(alignment: .leading, spacing: 10) {
            settingsRow
            actionsRow
            HStack(alignment: .top, spacing: 12) {
                screenArea
                ControllerPanel(instance: instance)
            }
            LogPane(lines: loop.log, total: loop.logTotal)
                .frame(width: contentWidth, height: 150)
        }
        .padding(12)
        .fixedSize()
    }

    // MARK: toolbar

    private var settingsRow: some View {
        HStack(spacing: 14) {
            Picker("Device", selection: $instance.device) {
                ForEach(DeviceProfile.all) { d in
                    Text(verbatim: "\(d.name) (\(d.width)×\(d.height), \(String(format: "%.2f", d.diagonalInches))\")").tag(d)
                }
            }
            .fixedSize()
            Picker("Display", selection: $instance.mode) {
                Text("Device pixels").tag(DisplayMode.devicePixels)
                Text("True size").tag(DisplayMode.trueSize)
            }
            .fixedSize()
            HStack(spacing: 6) {
                Text("SD").foregroundStyle(.secondary)
                Text(abbreviated(instance.sdFolder.path))
                    .lineLimit(1).truncationMode(.middle)
                    .frame(maxWidth: 260, alignment: .leading)
                    .help(instance.sdFolder.path)
                Button("Choose…") { instance.chooseFolder() }
                    .disabled(instance.scriptRunning != nil)
            }
            if !instance.sharing.isEmpty {
                Label("Shared SD folder", systemImage: "exclamationmark.triangle.fill")
                    .foregroundStyle(.orange)
                    .help("Also used by instance \(instance.sharing.joined(separator: ", ")): settings and recents in .userdata are shared.")
            }
            Spacer(minLength: 0)
        }
        .frame(width: contentWidth)
    }

    private var actionsRow: some View {
        HStack(spacing: 8) {
            Button("Launch") { instance.launch() }
                .keyboardShortcut("l", modifiers: .command)
                .disabled(instance.scriptRunning != nil)
            Button("Relaunch") { instance.relaunch() }
                .keyboardShortcut("r", modifiers: .command)
                .disabled(instance.scriptRunning != nil || loop.device == nil)
            Button("Stop") { instance.stop() }
                .keyboardShortcut(".", modifiers: .command)
                .disabled(loop.state != .running)
            Divider().frame(height: 18)
            Button("Prepare SD card") { instance.prepareSD() }
                .disabled(instance.scriptRunning != nil)
            Button("Import from card…") { instance.chooseImportSource() }
                .disabled(instance.scriptRunning != nil)
            Divider().frame(height: 18)
            Button { instance.showKeys.toggle() } label: { Label("Keys", systemImage: "keyboard") }
                .popover(isPresented: $instance.showKeys, arrowEdge: .bottom) { KeyHelp(instance: instance) }
            Spacer(minLength: 12)
            if let s = instance.scriptRunning {
                ProgressView().controlSize(.small)
                Text("\(s)…").foregroundStyle(.secondary)
            } else {
                Text(stateText).foregroundStyle(.secondary)
            }
        }
        .frame(width: contentWidth)
    }

    private var stateText: String {
        switch loop.state {
        case .running: return loop.childPID > 0 ? "running (pid \(loop.childPID))" : "starting…"
        case .stopped: return "stopped"
        case .exited(let c): return "exited (code \(c))"
        }
    }

    // MARK: screen

    private var screenArea: some View {
        ZStack {
            ScreenView(screen: loop.screen, smooth: instance.mode == .trueSize && instance.scale != 1)
            switch loop.state {
            case .exited(let code):
                Color.black.opacity(0.6)
                Text("nextui exited (code \(code))")
                    .font(.title2.weight(.semibold)).foregroundStyle(.white)
            case .stopped:
                Color.black.opacity(loop.screen == nil ? 0 : 0.45)
                Text(loop.screen == nil ? "Press Launch to start nextui" : "nextui stopped")
                    .font(.title3).foregroundStyle(.white.opacity(0.85))
            case .running:
                EmptyView()
            }
        }
        .frame(width: screenSize.width, height: screenSize.height)
        .background(Color.black)
        .help("\(instance.device.name): \(instance.device.width)×\(instance.device.height) device px shown at \(Int(screenSize.width))×\(Int(screenSize.height)) pt")
    }

    private func abbreviated(_ path: String) -> String {
        let home = NSHomeDirectory()
        return path.hasPrefix(home) ? "~" + path.dropFirst(home.count) : path
    }
}

struct LogPane: View {
    let lines: [String]
    /// Lines ever appended: keeps growing after lines hits LaunchLoop.maxLogLines.
    let total: Int

    var body: some View {
        ScrollViewReader { proxy in
            ScrollView([.vertical]) {
                LazyVStack(alignment: .leading, spacing: 0) {
                    ForEach(Array(lines.enumerated()), id: \.offset) { i, line in
                        Text(line)
                            .font(.system(size: 11, design: .monospaced))
                            .foregroundStyle(line.contains("[desktop] skipped") ? .secondary : .primary)
                            .frame(maxWidth: .infinity, alignment: .leading)
                            .id(i)
                    }
                }
                .textSelection(.enabled)
                .padding(6)
            }
            .background(Color(nsColor: .textBackgroundColor))
            .overlay(RoundedRectangle(cornerRadius: 6).stroke(Color(nsColor: .separatorColor)))
            .onChange(of: total) { _, _ in
                if !lines.isEmpty { proxy.scrollTo(lines.count - 1, anchor: .bottom) }
            }
        }
    }
}

struct KeyHelp: View {
    @ObservedObject var instance: Instance

    var body: some View {
        VStack(alignment: .leading, spacing: 8) {
            Text("\(instance.device.name) keys").font(.headline)
            Grid(alignment: .leading, horizontalSpacing: 16, verticalSpacing: 3) {
                ForEach(instance.buttons) { b in
                    GridRow {
                        Text(b.label)
                        Text(b.key).font(.system(.body, design: .monospaced)).foregroundStyle(.secondary)
                    }
                }
            }
            Divider()
            Text("Keys for buttons this device lacks do nothing.\nPower: tap = sleep / wake, hold 1 s = power off.\nRight-click (or Control-click) a panel button to hold it.\n⌘L Launch, ⌘R Relaunch, ⌘. Stop, ⌘N new window.")
                .font(.caption).foregroundStyle(.secondary)
                .fixedSize(horizontal: false, vertical: true)
        }
        .padding(14)
        .frame(width: 300)
    }
}
