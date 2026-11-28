// Which sources (panel mouse, keyboard, latch) hold each button, and which button
// events the running child (nextui, or a tool in its place) must be sent. A child sees a
// down when the first source presses a button and an up when the last one lets go.
//
// Every child start forgets everything (forget()): its input ring starts empty, so it
// has seen no down; a key or mouse button still held at the switch then ends without
// an up (a stray up would read as a release in PAD: ui_contextmenu closes on MENU's,
// the game switcher acts on A's), and a latch shows released, as the child sees it.
import Foundation

struct ButtonState {
    enum Source: Hashable { case mouse, key, latch }

    private var sources: [String: Set<Source>] = [:]
    /// A click on a latched button only releases it; its mouse-up is swallowed.
    private var swallowUp: Set<String> = []

    /// Buttons the child currently sees held (lit on the panel), and the latched ones.
    var lit: Set<String> { Set(sources.filter { !$0.value.isEmpty }.keys) }
    var latched: Set<String> { Set(sources.filter { $0.value.contains(.latch) }.keys) }
    func sources(of button: String) -> Set<Source> { sources[button] ?? [] }

    /// A source pressed / released a button: true = send a down, false = send an up,
    /// nil = nothing changes for the child.
    mutating func set(_ button: String, _ source: Source, _ down: Bool) -> Bool? {
        var s = sources[button] ?? []
        let was = !s.isEmpty
        if down { s.insert(source) } else { s.remove(source) }
        sources[button] = s.isEmpty ? nil : s
        let now = !s.isEmpty
        return was != now ? now : nil
    }

    mutating func mouseDown(_ button: String) -> Bool? {
        if latched.contains(button) {
            swallowUp.insert(button)
            return set(button, .latch, false)
        }
        return set(button, .mouse, true)
    }

    mutating func mouseUp(_ button: String) -> Bool? {
        if swallowUp.remove(button) != nil { return nil }
        return set(button, .mouse, false)
    }

    mutating func toggleLatch(_ button: String) -> Bool? {
        set(button, .latch, !latched.contains(button))
    }

    /// A new child started (or none runs): nothing is held, nothing is latched, and the
    /// ends of presses made before it are not sent.
    mutating func forget() {
        sources = [:]
        swallowUp = []
    }
}
