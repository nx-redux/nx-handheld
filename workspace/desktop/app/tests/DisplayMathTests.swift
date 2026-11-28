import Foundation

func runDisplayMathTests() {
    let brick = DeviceProfile.brick, sps = DeviceProfile.smartProS

    var r = pointsPerDevicePixel(mode: .devicePixels, device: brick, screenPointsWidth: 1512, screenWidthMM: 302)
    check(r.scale == 1.0 && !r.fellBack, "devicePixels -> (1.0, false), got \(r)")

    r = pointsPerDevicePixel(mode: .trueSize, device: brick, screenPointsWidth: 1512, screenWidthMM: 302)
    let brickWant = (1512 / (302 / 25.4)) / 400
    check(approx(r.scale, brickWant, 0.001) && approx(r.scale, 0.3180, 0.001) && !r.fellBack,
          "trueSize Brick 1512pt/302mm -> \(brickWant) false, got \(r)")

    r = pointsPerDevicePixel(mode: .trueSize, device: sps, screenPointsWidth: 1512, screenWidthMM: 302)
    let spsWant = (1512 / (302 / 25.4)) / 296.06
    check(approx(r.scale, spsWant, 0.001) && !r.fellBack, "trueSize Smart Pro S -> \(spsWant) false, got \(r)")

    r = pointsPerDevicePixel(mode: .trueSize, device: brick, screenPointsWidth: 1512, screenWidthMM: 0)
    check(r.scale == 1.0 && r.fellBack, "screenWidthMM 0 -> (1.0, true), got \(r)")
    r = pointsPerDevicePixel(mode: .trueSize, device: brick, screenPointsWidth: 0, screenWidthMM: 302)
    check(r.scale == 1.0 && r.fellBack, "screenPointsWidth 0 -> (1.0, true), got \(r)")

    // the physical diagonal comes out at the device's: Brick Pro on the same screen
    let bp = DeviceProfile.brickPro
    r = pointsPerDevicePixel(mode: .trueSize, device: bp, screenPointsWidth: 1512, screenWidthMM: 302)
    let diagInches = hypot(Double(bp.width), Double(bp.height)) * r.scale / (1512 / (302 / 25.4))
    check(approx(diagInches, 3.95, 0.001), "Brick Pro true-size diagonal 3.95 in, got \(diagInches)")

    // profiles
    check(DeviceProfile.all.map(\.id) == ["brick", "brickpro", "smartpros"], "DeviceProfile.all ids")
    check(brick.platform == "tg5040" && brick.deviceEnv == "brick" && brick.width == 1024 && brick.height == 768
          && brick.diagonalInches == 3.2, "Brick profile")
    check(bp.platform == "tg5040" && bp.deviceEnv == "brickpro" && bp.diagonalInches == 3.95, "Brick Pro profile")
    check(sps.platform == "tg5050" && sps.deviceEnv == nil && sps.width == 1280 && sps.height == 720
          && sps.diagonalInches == 4.96, "Smart Pro S profile")
}

func runKeyMapTests(buildDir: String) {
    let json = """
    [{"device": "brick", "button": "A", "scancode": 27, "label": "X"},
     {"device": "brick", "button": "L3", "scancode": 32, "label": "3"},
     {"device": "brickpro", "button": "L4", "scancode": 34, "label": "5"},
     {"device": "brickpro", "button": "HOME", "scancode": 11, "label": "H"}]
    """
    guard let km = try? KeyMap(data: Data(json.utf8)) else { check(false, "KeyMap(data:) parses"); return }
    let b = km.buttons(for: .brick)
    check(b.map(\.button) == ["A", "L3"], "brick buttons in file order, got \(b.map(\.button))")
    check(b.first?.scancode == 27 && b.first?.key == "X" && b.first?.label == "A", "brick A: scancode 27, key X, label A")
    check(b.last?.label == "FN1", "Brick L3 labelled FN1, got \(b.last?.label ?? "-")")
    let p = km.buttons(for: .brickPro)
    check(p.map(\.label) == ["FN1", "Home"], "Brick Pro L4 = FN1, HOME = Home, got \(p.map(\.label))")
    check(km.buttons(for: .smartProS).isEmpty, "no smartpros rows -> no buttons")
    check(km.button(scancode: 11, for: .brick) == nil && km.button(scancode: 11, for: .brickPro)?.button == "HOME",
          "scancode lookup is per device")

    // the generated file
    let url = URL(fileURLWithPath: buildDir).appendingPathComponent("keymap.json")
    if let real = try? KeyMap(contentsOf: url) {
        let brick = Set(real.buttons(for: .brick).map(\.button))
        let bpro = Set(real.buttons(for: .brickPro).map(\.button))
        let sps = Set(real.buttons(for: .smartProS).map(\.button))
        check(!brick.contains("L4") && !brick.contains("R4") && !brick.contains("HOME") && brick.contains("L3"),
              "keymap.json: Brick has no L4/R4/HOME")
        check(bpro.isSuperset(of: ["L4", "R4", "HOME", "L3", "R3"]), "keymap.json: Brick Pro has L4/R4/HOME")
        check(sps.contains("HOME") && !sps.contains("L4"), "keymap.json: Smart Pro S has HOME, no L4")
        check(real.buttons(for: .brick).first(where: { $0.button == "RIGHT" })?.scancode == 79, "keymap.json: Right = 79")
    } else {
        check(false, "load \(url.path)")
    }
}
