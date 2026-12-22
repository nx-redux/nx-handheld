// NX Redux Desktop: runs the host-built nextui and shows its screen in the window.
// Each window is one instance (its own LaunchLoop + SharedScreen, id "<pid>-<n>");
// File > New Window (⌘N) opens another. Spec "Multiple instances".
import AppKit
import SwiftUI

@MainActor
final class AppDelegate: NSObject, NSApplicationDelegate {
    func applicationDidFinishLaunching(_ notification: Notification) {
        DebugControl.startIfRequested()
    }

    func applicationShouldTerminateAfterLastWindowClosed(_ sender: NSApplication) -> Bool { true }

    /// Quit: stop every nextui and remove the instance dirs + shm.
    func applicationWillTerminate(_ notification: Notification) {
        for i in Instance.all { i.close() }
        LaunchLoop.killStopping()
    }
}

@main
struct NXReduxDesktopApp: App {
    @NSApplicationDelegateAdaptor(AppDelegate.self) private var appDelegate

    init() {
        // instance dirs, shm and orphaned nextuis left by app processes that died
        LaunchLoop.reapStaleInstances()
    }

    var body: some Scene {
        WindowGroup(id: "instance") {
            InstanceWindow()
        }
        .windowResizability(.contentSize)
    }
}

/// One window = one instance. The instance is removed when the window closes
/// (Instance.attach observes NSWindow.willCloseNotification).
struct InstanceWindow: View {
    @StateObject private var instance = Instance()
    @Environment(\.openWindow) private var openWindow

    var body: some View {
        ContentView(instance: instance)
            .background(WindowAccessor { instance.attach(window: $0) })
            .onAppear { DebugControl.openWindow = { openWindow(id: "instance") } }
            // no .onDisappear close: the instance closes on NSWindow.willClose (and on
            // quit) only, so hiding or minimizing a window never stops its nextui

    }
}

/// Hands the hosting NSWindow to the instance once the view is in a window.
struct WindowAccessor: NSViewRepresentable {
    let onWindow: (NSWindow) -> Void

    final class Probe: NSView {
        var onWindow: ((NSWindow) -> Void)?
        override func viewDidMoveToWindow() {
            super.viewDidMoveToWindow()
            if let w = window { onWindow?(w) }
        }
    }

    func makeNSView(context: Context) -> Probe {
        let v = Probe()
        v.onWindow = onWindow
        return v
    }

    func updateNSView(_ nsView: Probe, context: Context) {}
}
