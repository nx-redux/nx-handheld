// The devices the desktop app can show, and the key map (build/keymap.json, generated
// from platform/desktop_keys.h by tools/keymap_gen.c).
import Foundation

struct DeviceProfile: Identifiable, Hashable, Sendable {
    /// Also the "device" value in keymap.json.
    let id: String
    let name: String
    /// "tg5040" | "tg5050": which nextui binary (binDir/<platform>/nextui).
    let platform: String
    /// The DEVICE env for nextui; nil = not set (Smart Pro S).
    let deviceEnv: String?
    let width: Int
    let height: Int
    let diagonalInches: Double

    static let brick = DeviceProfile(id: "brick", name: "Brick", platform: "tg5040", deviceEnv: "brick",
                                     width: 1024, height: 768, diagonalInches: 3.2)
    static let brickPro = DeviceProfile(id: "brickpro", name: "Brick Pro", platform: "tg5040", deviceEnv: "brickpro",
                                        width: 1024, height: 768, diagonalInches: 3.95)
    static let smartProS = DeviceProfile(id: "smartpros", name: "Smart Pro S", platform: "tg5050", deviceEnv: nil,
                                         width: 1280, height: 720, diagonalInches: 4.96)
    static let all: [DeviceProfile] = [.brick, .brickPro, .smartProS]

    static func byID(_ id: String) -> DeviceProfile? { all.first { $0.id == id } }

    /// Device pixels per inch.
    var ppi: Double { hypot(Double(width), Double(height)) / diagonalInches }
}

/// One physical button of a device, as the controller panel shows it.
struct PanelButton: Identifiable, Hashable, Sendable {
    /// keymap.json token, upper case: UP DOWN LEFT RIGHT A B X Y L1 R1 L2 R2 SELECT START
    /// MENU L3 R3 L4 R4 HOME PLUS MINUS POWER. Task 8 lays the panel out by this.
    let button: String
    /// Panel text: the device's name for the button ("A", "Select", "FN1", "Home", ...).
    let label: String
    /// The Mac key for it (keymap.json "label": "X", "Right Shift", "Esc", ...).
    let key: String
    /// SDL scancode pushed into the shm.
    let scancode: UInt32
    var id: String { button }
}

struct KeyMap: Sendable {
    struct Entry: Decodable, Sendable {
        let device: String
        let button: String
        let scancode: Int
        let label: String
    }
    let entries: [Entry]

    init(data: Data) throws { entries = try JSONDecoder().decode([Entry].self, from: data) }
    init(contentsOf url: URL) throws { try self.init(data: Data(contentsOf: url)) }

    /// The device's buttons, in keymap.json order. Buttons it lacks are absent.
    func buttons(for device: DeviceProfile) -> [PanelButton] {
        entries.filter { $0.device == device.id }.map {
            PanelButton(button: $0.button, label: KeyMap.panelLabel($0.button, device: device), key: $0.label,
                        scancode: UInt32(clamping: $0.scancode))
        }
    }

    func button(scancode: UInt32, for device: DeviceProfile) -> PanelButton? {
        buttons(for: device).first { $0.scancode == scancode }
    }

    /// Brick's L3/R3 are its FN1/FN2 keys (it has no sticks); Brick Pro's FN keys are L4/R4.
    static func panelLabel(_ button: String, device: DeviceProfile) -> String {
        switch (device.id, button) {
        case ("brick", "L3"), ("brickpro", "L4"): return "FN1"
        case ("brick", "R3"), ("brickpro", "R4"): return "FN2"
        default: break
        }
        switch button {
        case "UP": return "Up"
        case "DOWN": return "Down"
        case "LEFT": return "Left"
        case "RIGHT": return "Right"
        case "SELECT": return "Select"
        case "START": return "Start"
        case "MENU": return "Menu"
        case "HOME": return "Home"
        case "PLUS": return "Vol+"
        case "MINUS": return "Vol-"
        case "POWER": return "Power"
        default: return button
        }
    }
}
